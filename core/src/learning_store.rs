use std::collections::{BTreeMap, BTreeSet, VecDeque};
use std::fs::{File, OpenOptions};
use std::io::{Read, Write};
use std::path::Path;
use std::sync::{Arc, Condvar, Mutex, MutexGuard};
use std::thread::JoinHandle;
use std::time::{Duration, Instant};
use anyhow::{anyhow, bail, Context, Result};
use serde_json::{json, Value};
use crate::learn::{self, Change, EnglishWord, NewWord};
use crate::HistoryEntry;

const ACTORS: usize = 64;
const UNDO_MAX: usize = learn::JOURNAL_MAX * 3;
const MAX_BYTES: usize = 32 * 1024 * 1024;
const QUIET: Duration = Duration::from_millis(300);
const MAX_DELAY: Duration = Duration::from_secs(2);
const REFRESH: Duration = Duration::from_secs(1);
const CANONICAL: &str = "learning.v1.json";

#[derive(Clone, Debug, PartialEq)]
pub struct UserWord { pub pinyin: String, pub frequency: f64, pub automatic: bool }
#[derive(Clone, Debug, Default, PartialEq)]
pub struct Snapshot {
    pub user: BTreeMap<String, UserWord>,
    pub words: BTreeMap<String, HistoryEntry>,
    pub pairs: BTreeMap<(String, String), HistoryEntry>,
    pub new_words: BTreeMap<String, NewWord>,
    pub forgotten: BTreeMap<String, u64>,
    pub english: BTreeMap<String, EnglishWord>,
}
#[derive(Clone, Debug)]
enum Operation { Change(Change), Undo(u64), Forget(String, u64), PutUser(String,String,f64), RemoveUser(String), Pinyin(String,String,f64,bool,u64), English(Change,f64) }
#[derive(Clone, Debug)]
struct Event { sequence: u64, operation: Operation }
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
struct Stamp { slot: usize, epoch: u64, sequence: u64 }
#[derive(Clone, Debug)]
struct UndoEntry { sequence: u64, change: Change, user_automatic: bool, previous_version: Option<Stamp> }
#[derive(Clone, Debug, Default)]
struct Receipt { epoch: u64, through: u64, undo: VecDeque<UndoEntry> }
#[derive(Clone, Debug)]
struct State { generation: u64, snapshot: Snapshot, receipts: Vec<Receipt>, versions: BTreeMap<String,Stamp> }
impl Default for State {
    fn default()->Self { Self {generation:0,snapshot:Snapshot::default(),receipts:vec![Receipt::default();ACTORS],versions:BTreeMap::new()} }
}
struct Actor { slot:usize, epoch:u64, _lease:FileLock }
struct Completion { state:State,slot:usize,epoch:u64 }
#[derive(Default)]
struct Memory {
    events:VecDeque<Event>,marks:BTreeMap<u64,Vec<u64>>,next_sequence:u64,
    first_change:Option<Instant>,last_change:Option<Instant>,flush:bool,stop:bool,enabled:bool,
    completion:Option<Arc<Completion>>,baseline:Option<Arc<Completion>>,errors:VecDeque<String>,
}
#[derive(Default)]
struct Shared { memory:Mutex<Memory>,wake:Condvar,finished:Condvar }
impl Shared {
    fn lock(&self)->MutexGuard<'_,Memory>{self.memory.lock().unwrap_or_else(|e|e.into_inner())}
    fn error(&self,message:String){let mut m=self.lock();if m.errors.back()!=Some(&message){if m.errors.len()==16{m.errors.pop_front();}m.errors.push_back(message);}self.finished.notify_all();}
}
#[derive(Default)]
pub struct LearningStore { shared:Arc<Shared>,worker:Mutex<Option<JoinHandle<()>>> }
pub struct PollUpdate { pub snapshot:Option<Snapshot>,pub error:Option<String> }
impl LearningStore {
    pub fn start(&self,directory:&Path)->Result<()> {
        if directory.as_os_str().is_empty(){bail!("学习目录不能为空");}
        let mut worker=self.worker.lock().map_err(|_|anyhow!("learning worker lock poisoned"))?;
        if worker.is_some(){return Ok(());}
        self.shared.lock().enabled=true;
        let shared=self.shared.clone();let directory=directory.to_path_buf();
        let handle=std::thread::Builder::new().name("wowtype-learning".into()).spawn(move||{let observed=shared.clone();if std::panic::catch_unwind(std::panic::AssertUnwindSafe(||run(shared,directory))).is_err(){observed.error("学习后台线程发生panic，未确认事件仍保留，未回退同步写盘".into());}})
            .context("无法启动后台学习保存线程；没有同步写盘")?;
        *worker=Some(handle);Ok(())
    }
    fn record(&self,operation:Operation,mark:Option<u64>){
        let mut m=self.shared.lock();if !m.enabled{return;}let Some(sequence)=m.next_sequence.checked_add(1)else{if m.errors.len()<16{m.errors.push_back("学习事件序号已用尽，原磁盘数据未覆盖".into());}return;};
        m.next_sequence=sequence;m.events.push_back(Event{sequence,operation});
        if let Some(mark)=mark{m.marks.entry(mark).or_default().push(sequence);while m.marks.len()>learn::JOURNAL_MAX{m.marks.pop_first();}}
        let now=Instant::now();m.first_change.get_or_insert(now);m.last_change=Some(now);self.shared.wake.notify_all();
    }
    pub fn change(&self,mark:u64,change:Change,english_threshold:f64){
        match change {
            Change::LastWord{..}|Change::UserWord{..}|Change::NewWord{..}=>{},
            Change::EnglishWord{..}=>self.record(Operation::English(change,english_threshold),Some(mark)),
            _=>self.record(Operation::Change(change),Some(mark)),
        }
    }
    pub fn enabled(&self)->bool { self.shared.lock().enabled }
    pub fn undo(&self,mark:u64)->bool {
        let targets=self.shared.lock().marks.get(&mark).cloned().unwrap_or_default();
        let recorded=!targets.is_empty();
        for target in targets.into_iter().rev(){self.record(Operation::Undo(target),None);}
        recorded
    }
    pub fn report_error(&self,error:String){self.shared.error(error);}
    pub fn preview(&self)->Result<Option<Snapshot>> {
        let (baseline,events)={let m=self.shared.lock();let Some(baseline)=m.baseline.clone()else{return Ok(None);};(baseline,m.events.iter().cloned().collect::<Vec<_>>())};
        preview(&baseline,&events).map(Some)
    }
    pub fn pinyin(&self,mark:u64,word:&str,pinyin:&str,threshold:f64,composed:bool,at:u64){
        if crate::lexicon::parse_pinyin_keys(pinyin).is_ok(){self.record(Operation::Pinyin(word.into(),pinyin.into(),threshold,composed,at),Some(mark));}
    }
    pub fn forget(&self,word:&str,at:u64){self.record(Operation::Forget(word.into(),at),None);self.shared.lock().flush=true;self.shared.wake.notify_all();}
    pub fn put_user(&self,pinyin:&str,word:&str,frequency:f64){self.record(Operation::PutUser(word.into(),pinyin.into(),frequency),None);}
    pub fn remove_user(&self,word:&str){self.record(Operation::RemoveUser(word.into()),None);}
    pub fn submit(&self)->Result<()> {
        if self.worker.lock().map_err(|_|anyhow!("learning worker lock poisoned"))?.is_none(){bail!("学习保存线程尚未启动");}
        self.shared.wake.notify_all();Ok(())
    }
    pub fn wait(&self)->Result<()> {
        self.submit()?;let mut m=self.shared.lock();m.flush=true;self.shared.wake.notify_all();while !m.events.is_empty()||m.flush{if let Some(error)=m.errors.pop_front(){bail!(error);}m=self.shared.finished.wait(m).unwrap_or_else(|e|e.into_inner());}
        if let Some(error)=m.errors.pop_front(){bail!(error);}Ok(())
    }
    pub fn poll(&self)->PollUpdate {
        let(completion,events,error)={
            let mut m=self.shared.lock();
            let completion=m.completion.take();
            let events=if completion.is_some(){m.events.iter().cloned().collect::<Vec<_>>()}else{Vec::new()};
            (completion,events,m.errors.pop_front())
        };
        let Some(result)=completion else{return PollUpdate{snapshot:None,error};};
        match preview(&result,&events){Ok(snapshot)=>PollUpdate{snapshot:Some(snapshot),error},Err(e)=>PollUpdate{snapshot:None,error:Some(format!("内存学习刷新失败，保留当前学习：{e:#}"))}}
    }

}
fn preview(completion:&Completion,events:&[Event])->Result<Snapshot>{
    let mut state=completion.state.clone();
    state.apply(completion.slot,completion.epoch,events)?;
    Ok(state.snapshot)
}
impl Drop for LearningStore {
    fn drop(&mut self){self.shared.lock().stop=true;self.shared.wake.notify_all();if let Some(worker)=self.worker.get_mut().unwrap_or_else(|e|e.into_inner()).take(){let _=worker.join();}}
}
fn run(shared:Arc<Shared>,directory:std::path::PathBuf){
    let mut actor=None;let mut last_refresh=Instant::now().checked_sub(REFRESH).unwrap_or_else(Instant::now);let mut seen_generation=None;
    loop {
        let(events,stop)={let mut m=shared.lock();loop{let now=Instant::now();let due=!m.events.is_empty()&&(m.flush||m.stop||m.last_change.is_some_and(|t|now.duration_since(t)>=QUIET)||m.first_change.is_some_and(|t|now.duration_since(t)>=MAX_DELAY));
            if m.stop||m.flush||due||now.duration_since(last_refresh)>=REFRESH{break;}
            let wait=if m.events.is_empty(){REFRESH.saturating_sub(now.duration_since(last_refresh))}else{QUIET.min(REFRESH.saturating_sub(now.duration_since(last_refresh)))};
            m=shared.wake.wait_timeout(m,wait).unwrap_or_else(|e|e.into_inner()).0;
        }(m.events.iter().cloned().collect::<Vec<_>>(),m.stop)};
        let result=(||->Result<(State,u64,Option<String>)>{
            std::fs::create_dir_all(&directory).context("创建学习目录")?;
            if actor.is_none(){actor=Some(acquire_actor(&directory)?);}
            let actor=actor.as_ref().unwrap();let _lock=FileLock::open(&directory.join("learning.lock"),false)?;
            let mut state=read_state(&directory)?;let before=(state.receipts[actor.slot].epoch,state.receipts[actor.slot].through);
            let through=state.apply(actor.slot,actor.epoch,&events)?;let changed=!events.is_empty()&&before!=(actor.epoch,through);
            let warning=if changed{state.generation=state.generation.checked_add(1).context("学习版本已用尽")?;state.prune();atomic_write(&directory.join(CANONICAL),&state.encode()?)?;
                export_legacy(&directory,&state.snapshot).err().map(|e|format!("学习已提交，兼容导出失败，下次重试：{e:#}"))
            }else if directory.join(CANONICAL).is_file(){export_legacy_if_needed(&directory,&state.snapshot).err().map(|e|format!("学习兼容导出失败：{e:#}"))}else{None};
            Ok((state,through,warning))
        })();last_refresh=Instant::now();
        match result {
            Ok((state,through,warning))=>{let identity=actor.as_ref().unwrap();let mut m=shared.lock();while m.events.front().is_some_and(|e|e.sequence<=through){m.events.pop_front();}if m.events.is_empty(){m.first_change=None;m.last_change=None;}
                if seen_generation!=Some(state.generation)||!events.is_empty(){seen_generation=Some(state.generation);let completion=Arc::new(Completion{state,slot:identity.slot,epoch:identity.epoch});m.baseline=Some(completion.clone());m.completion=Some(completion);}
                if let Some(warning)=warning { if m.errors.back()!=Some(&warning) { if m.errors.len()==16 { m.errors.pop_front(); } m.errors.push_back(warning); } }
                m.flush=false;shared.finished.notify_all();drop(m);
            }
            Err(e)=>{shared.error(format!("学习保存/刷新失败，未确认事件仍保留：{e:#}"));let mut m=shared.lock();m.flush=false;shared.finished.notify_all();if !stop{m=shared.wake.wait_timeout(m,REFRESH).unwrap_or_else(|e|e.into_inner()).0;}drop(m);}
        }
        if stop{return;}
    }
}
fn acquire_actor(directory:&Path)->Result<Actor>{
    for slot in 0..ACTORS{match FileLock::open(&directory.join(format!("learning.lease.{slot:02}")),true){
        Ok(lease)=>{let _lock=FileLock::open(&directory.join("learning.lock"),false)?;let state=read_state(directory)?;let epoch=state.receipts[slot].epoch.checked_add(1).context("学习租约版本已用尽")?;return Ok(Actor{slot,epoch,_lease:lease});},
        Err(e)if e.downcast_ref::<std::io::Error>().is_some_and(lock_busy)=>{},Err(e)=>return Err(e).context("取得学习租约"),}}
    bail!("64个学习租约槽均在使用，未覆盖或丢弃待保存事件")
}
fn entry_delta(before:Option<HistoryEntry>,after:Option<HistoryEntry>)->(f64,u64){let at=before.map_or(0,|e|e.last_used_ms).max(after.map_or(0,|e|e.last_used_ms));(after.map_or(0.0,|e|learn::decayed(e,at))-before.map_or(0.0,|e|learn::decayed(e,at)),at)}
fn add_delta(before:Option<HistoryEntry>,delta:f64,at:u64)->Option<HistoryEntry>{let time=at.max(before.map_or(0,|e|e.last_used_ms));let delta=delta*0.5f64.powf(time.saturating_sub(at)as f64/learn::HALF_LIFE_MS);let count=before.map_or(0.0,|e|learn::decayed(e,time))+delta;(count>1e-10).then_some(HistoryEntry{count,last_used_ms:time})}
fn set<K:Ord,V>(map:&mut BTreeMap<K,V>,key:K,value:Option<V>){match value{Some(value)=>{map.insert(key,value);},None=>{map.remove(&key);}}}
fn private_history_word(word:&str)->bool { word.is_empty() || word.is_ascii() || word.contains(['\t','\n','\r']) }
fn version_key(change:&Change)->Option<String>{match change{Change::UserWord{word,..}=>Some(format!("u\0{word}")),Change::NewWord{word,..}=>Some(format!("n\0{word}")),Change::EnglishWord{key,..}=>Some(format!("e\0{key}")),_=>None}}
impl State {
    fn apply(&mut self,slot:usize,epoch:u64,events:&[Event])->Result<u64>{
        if self.receipts[slot].epoch>epoch{bail!("过期学习租约，事件未应用");}
        if self.receipts[slot].epoch!=epoch{self.receipts[slot]=Receipt{epoch,..Receipt::default()};}
        let mut previous=0;
        for event in events{
            if event.sequence<=previous{bail!("学习事件顺序不合法");}previous=event.sequence;
            if event.sequence<=self.receipts[slot].through{continue;}
            if event.sequence!=self.receipts[slot].through+1{bail!("学习事件有缺口，未跳过未确认增量");}
            let stamp=Stamp{slot,epoch,sequence:event.sequence};
            match &event.operation{
                Operation::Change(Change::UserWord{..}|Change::NewWord{..})=>{},
                Operation::Change(change)=>self.record_change(stamp,change.clone(),None),
                Operation::English(change,threshold)=>self.record_change(stamp,change.clone(),Some(*threshold)),
                Operation::Undo(target)=>{
                    let mut originals=Vec::new();
                    let undo=&mut self.receipts[slot].undo;
                    while let Some(index)=undo.iter().position(|e|e.sequence==*target){originals.push(undo.remove(index).unwrap());}
                    for original in originals.into_iter().rev(){
                        let key=version_key(&original.change);
                        let target_stamp=Stamp{sequence:*target,..stamp};
                        let change=reverse(original.change);
                        self.apply_change(change.clone(),stamp,Some(target_stamp));
                        if key.as_ref().is_some_and(|k|self.versions.get(k)==Some(&stamp)){
                            if let Change::UserWord{word,..}=change {if let Some(user)=self.snapshot.user.get_mut(&word){user.automatic=original.user_automatic;}}
                            set(&mut self.versions,key.unwrap(),original.previous_version);
                        }
                    }
                }
                Operation::Pinyin(word,pinyin,threshold,composed,at)=>{
                    let heat=self.snapshot.words.get(word).map_or(0.0,|e|e.count);
                    let forgotten=private_history_word(word)||self.snapshot.forgotten.get(word).is_some_and(|cutoff|*at<=*cutoff);
                    let pending=self.snapshot.new_words.get(word).cloned();
                    let fresh_pending=pending.as_ref().is_some_and(|seen|at.abs_diff(seen.at_ms)<=learn::NEW_WORD_TTL_MS);
                    if !forgotten {
                        if heat+0.01>=*threshold || fresh_pending || (*composed && self.snapshot.user.contains_key(word)) {
                            if pending.is_some() {self.record_change(stamp,Change::NewWord{word:word.clone(),before:pending,after:None},None);}
                            let frequency=(1000.0*heat.round().max(1.0)).min(50_000.0);
                            self.record_change(stamp,Change::UserWord{word:word.clone(),before:None,after:Some((pinyin.clone(),frequency))},None);
                        } else if *composed && pending.as_ref().map_or(true,|seen|*at>seen.at_ms) {
                            self.record_change(stamp,Change::NewWord{word:word.clone(),before:pending,after:Some(NewWord{pinyin:pinyin.clone(),at_ms:*at})},None);
                        }
                    }
                }
                Operation::Forget(word,at)=>self.forget(word,*at),
                Operation::PutUser(word,pinyin,frequency)=>{self.snapshot.forgotten.remove(word);self.snapshot.user.insert(word.clone(),UserWord{pinyin:pinyin.clone(),frequency:*frequency,automatic:false});self.versions.insert(format!("u\0{word}"),stamp);}
                Operation::RemoveUser(word)=>{self.snapshot.user.remove(word);self.versions.insert(format!("u\0{word}"),stamp);}
            }
            self.receipts[slot].through=event.sequence;
        }
        Ok(self.receipts[slot].through)
    }
    fn record_change(&mut self,stamp:Stamp,change:Change,english_threshold:Option<f64>){
        let previous_version=version_key(&change).and_then(|key|self.versions.get(&key).copied());
        let automatic=match &change{Change::UserWord{word,..}=>self.snapshot.user.get(word).is_some_and(|u|u.automatic),_=>false};
        if let Some(mut change)=self.apply_change(change,stamp,None){
            if let (Some(threshold),Change::EnglishWord{key,after:Some(after),..})=(english_threshold,&mut change){
                after.learned|=after.entry.count+0.01>=threshold;
                self.snapshot.english.insert(key.clone(),after.clone());
            }
            let undo=&mut self.receipts[stamp.slot].undo;
            undo.push_back(UndoEntry{sequence:stamp.sequence,change,user_automatic:automatic,previous_version});
            while undo.len()>UNDO_MAX{undo.pop_front();}
        }
    }
    fn apply_change(&mut self,change:Change,stamp:Stamp,undo_target:Option<Stamp>)->Option<Change>{
        let version=version_key(&change);let metadata_allowed=undo_target.map_or(true,|target|version.as_ref().and_then(|key|self.versions.get(key))==Some(&target));
        let changed=match change{
            Change::Word{word,before,after}=>{
                if private_history_word(&word) { return None; }
                let(delta,at)=entry_delta(before,after);if self.snapshot.forgotten.get(&word).is_some_and(|cutoff|at<=*cutoff){return None;}
                let before=self.snapshot.words.get(&word).copied();let after=add_delta(before,delta,at);set(&mut self.snapshot.words,word.clone(),after);
                if let Some(user)=self.snapshot.user.get_mut(&word){if user.automatic{user.frequency=(after.map_or(0.0,|e|e.count).round().max(1.0)*1000.0).min(50_000.0);}}
                Change::Word{word,before,after}
            }
            Change::Pair{prev,cur,before,after}=>{
                if private_history_word(&prev) || private_history_word(&cur) { return None; }
                let(delta,at)=entry_delta(before,after);if [&prev,&cur].iter().any(|w|self.snapshot.forgotten.get(*w).is_some_and(|cutoff|at<=*cutoff)){return None;}
                let key=(prev.clone(),cur.clone());let before=self.snapshot.pairs.get(&key).copied();let after=add_delta(before,delta,at);set(&mut self.snapshot.pairs,key,after);Change::Pair{prev,cur,before,after}
            }
            Change::UserWord{word,after,..}=>{
                if !metadata_allowed{return None;}
                if after.is_some() && self.snapshot.forgotten.get(&word).is_some_and(|cutoff| self.snapshot.words.get(&word).map_or(true, |e| e.last_used_ms <= *cutoff)) { return None; }
                let before=self.snapshot.user.get(&word).map(|u|(u.pinyin.clone(),u.frequency));
                let after=after.map(|(pinyin,frequency)|{let frequency=if undo_target.is_none(){(self.snapshot.words.get(&word).map_or(0.0,|e|e.count).round().max(1.0)*1000.0).min(50_000.0)}else{frequency};(pinyin,frequency)});
                set(&mut self.snapshot.user,word.clone(),after.as_ref().map(|(pinyin,frequency)|UserWord{pinyin:pinyin.clone(),frequency:*frequency,automatic:true}));Change::UserWord{word,before,after}
            }
            Change::NewWord{word,before,after}=>{
                if private_history_word(&word) { return None; }
                if !metadata_allowed{return None;}
                let at = before.as_ref().map_or(0, |e| e.at_ms).max(after.as_ref().map_or(0, |e| e.at_ms));
                if self.snapshot.forgotten.get(&word).is_some_and(|cutoff| at <= *cutoff) { return None; }
                if undo_target.is_none() && after.is_some() && self.snapshot.user.contains_key(&word){return None;}
                let before=self.snapshot.new_words.get(&word).cloned();
                if before==after{return None;}
                set(&mut self.snapshot.new_words,word.clone(),after.clone());Change::NewWord{word,before,after}
            }
            Change::EnglishWord{key,before,after}=>{
                let(delta,at)=entry_delta(before.as_ref().map(|e|e.entry),after.as_ref().map(|e|e.entry));
                if self.snapshot.forgotten.get(&key).or_else(||after.as_ref().and_then(|e|self.snapshot.forgotten.get(&e.text))).is_some_and(|cutoff|at<=*cutoff){return None;}
                let before=self.snapshot.english.get(&key).cloned();let entry=add_delta(before.as_ref().map(|e|e.entry),delta,at);
                let after=entry.map(|entry|{let info=if metadata_allowed{after.as_ref().or(before.as_ref())}else{before.as_ref().or(after.as_ref())}.unwrap();EnglishWord{text:info.text.clone(),entry,learned:if undo_target.is_some()&&metadata_allowed{info.learned}else{info.learned||before.as_ref().is_some_and(|e|e.learned)}}});
                set(&mut self.snapshot.english,key.clone(),after.clone());Change::EnglishWord{key,before,after}
            }
            Change::LastWord{..}=>return None,
        };
        if metadata_allowed{if let Some(key)=version{self.versions.insert(key,stamp);}}Some(changed)
    }
    fn forget(&mut self,word:&str,at:u64){
        let key=learn::english_word_key(word).unwrap_or_else(||word.to_string());
        let cutoff=self.snapshot.forgotten.get(&key).or_else(||self.snapshot.forgotten.get(word)).copied().unwrap_or(at).max(at);
        if key!=word{self.snapshot.forgotten.remove(word);}
        self.snapshot.forgotten.insert(key.clone(),cutoff);
        if self.snapshot.words.get(word).map_or(true,|e|e.last_used_ms<=cutoff){
            self.snapshot.words.remove(word);self.snapshot.user.remove(word);self.versions.remove(&format!("u\0{word}"));
        }
        self.snapshot.pairs.retain(|(prev,cur),e|(prev!=word&&cur!=word)||e.last_used_ms>cutoff);
        if self.snapshot.new_words.get(word).map_or(true,|e|e.at_ms<=cutoff){
            self.snapshot.new_words.remove(word);self.versions.remove(&format!("n\0{word}"));
        }
        let versions=&mut self.versions;
        self.snapshot.english.retain(|candidate,e|{
            let forgotten=(candidate==&key || learn::english_word_key(&e.text).as_deref()==Some(key.as_str()))&&e.entry.last_used_ms<=cutoff;
            if forgotten{versions.remove(&format!("e\0{candidate}"));}
            !forgotten
        });
        if !self.snapshot.english.contains_key(&key){self.versions.remove(&format!("e\0{key}"));}
    }
    fn prune(&mut self){
        let now=crate::now_ms();self.snapshot.words.retain(|_,e|learn::decayed(*e,now)>=learn::PRUNE_HEAT);self.snapshot.pairs.retain(|_,e|learn::decayed(*e,now)>=learn::PRUNE_HEAT);self.snapshot.english.retain(|_,e|learn::decayed(e.entry,now)>=learn::PRUNE_HEAT);
        self.snapshot.new_words.retain(|_,e|now.saturating_sub(e.at_ms)<=learn::NEW_WORD_TTL_MS);self.snapshot.forgotten.retain(|_,at|now.saturating_sub(*at)<=learn::FORGOTTEN_TTL_MS);
        let mut keep=BTreeSet::new();keep.extend(self.snapshot.user.keys().map(|k|format!("u\0{k}")));keep.extend(self.snapshot.new_words.keys().map(|k|format!("n\0{k}")));keep.extend(self.snapshot.english.keys().map(|k|format!("e\0{k}")));
        for receipt in &self.receipts{for undo in &receipt.undo{if let Some(key)=version_key(&undo.change){keep.insert(key);}}}self.versions.retain(|key,_|keep.contains(key));
    }
    fn encode(&self)->Result<Vec<u8>>{
        let receipts:Vec<Value>=self.receipts.iter().map(|r|json!({"epoch":r.epoch,"through":r.through,"undo":r.undo.iter().map(|e|json!([e.sequence,change_value(&e.change),e.user_automatic,e.previous_version.map(|s|json!([s.slot,s.epoch,s.sequence]))])).collect::<Vec<_>>()})).collect();
        let versions:Vec<Value>=self.versions.iter().map(|(key,s)|json!([key,s.slot,s.epoch,s.sequence])).collect();
        let bytes=serde_json::to_vec(&json!({"version":1,"generation":self.generation,"snapshot":snapshot_value(&self.snapshot),"receipts":receipts,"versions":versions}))?;
        if bytes.len()>MAX_BYTES{bail!("学习状态超过32MiB容量，原文件与未确认事件已保留");}Ok(bytes)
    }
    fn decode(data:&[u8])->Result<Self>{
        let value:Value=serde_json::from_slice(data).context("学习权威文件不是完整有效JSON")?;if uint(&value["version"])?!=1{bail!("不支持的学习文件版本");}
        let mut state=Self{generation:uint(&value["generation"])?,snapshot:parse_snapshot(&value["snapshot"])?,..Self::default()};let receipts=array(&value["receipts"])?;if receipts.len()!=ACTORS{bail!("学习receipt槽数量不合法");}
        for(slot,value)in receipts.iter().enumerate(){let receipt=&mut state.receipts[slot];receipt.epoch=uint(&value["epoch"])?;receipt.through=uint(&value["through"])?;let undo=array(&value["undo"])?;if undo.len()>UNDO_MAX{bail!("学习undo ledger超过容量");}
            for entry in undo{let r=array(entry)?;if r.len()!=3 && r.len()!=4{bail!("学习undo列数错误");}let sequence=uint(&r[0])?;if sequence>receipt.through{bail!("学习undo序号超过已确认水位");}let previous_version=if r.len()==4 && !r[3].is_null(){let v=row(&r[3],3)?;let slot=usize::try_from(uint(&v[0])?)?;if slot>=ACTORS{bail!("学习undo版本槽无效");}Some(Stamp{slot,epoch:uint(&v[1])?,sequence:uint(&v[2])?})}else{None};receipt.undo.push_back(UndoEntry{sequence,change:parse_change(&r[1])?,user_automatic:boolean(&r[2])?,previous_version});}}
        for entry in array(&value["versions"])?{let r=row(entry,4)?;let slot=usize::try_from(uint(&r[1])?)?;if slot>=ACTORS{bail!("学习版本槽不合法");}state.versions.insert(text(&r[0])?.into(),Stamp{slot,epoch:uint(&r[2])?,sequence:uint(&r[3])?});}Ok(state)
    }
}
fn reverse(change:Change)->Change{match change{
    Change::Word{word,before,after}=>Change::Word{word,before:after,after:before},Change::Pair{prev,cur,before,after}=>Change::Pair{prev,cur,before:after,after:before},
    Change::UserWord{word,before,after}=>Change::UserWord{word,before:after,after:before},Change::NewWord{word,before,after}=>Change::NewWord{word,before:after,after:before},
    Change::EnglishWord{key,before,after}=>Change::EnglishWord{key,before:after,after:before},Change::LastWord{before,after}=>Change::LastWord{before:after,after:before}}}
fn heat_value(e:HistoryEntry)->Value{json!([e.count,e.last_used_ms])}
fn new_value(e:&NewWord)->Value{json!([e.pinyin,e.at_ms])}
fn english_value(e:&EnglishWord)->Value{json!([e.text,heat_value(e.entry),e.learned])}
fn option_value<T>(entry:&Option<T>,convert:impl FnOnce(&T)->Value)->Value{entry.as_ref().map(convert).unwrap_or(Value::Null)}
fn change_value(change:&Change)->Value{match change{
    Change::Word{word,before,after}=>json!(["w",word,option_value(before,|e|heat_value(*e)),option_value(after,|e|heat_value(*e))]),
    Change::Pair{prev,cur,before,after}=>json!(["p",prev,cur,option_value(before,|e|heat_value(*e)),option_value(after,|e|heat_value(*e))]),
    Change::UserWord{word,before,after}=>json!(["u",word,before,after]),Change::NewWord{word,before,after}=>json!(["n",word,option_value(before,new_value),option_value(after,new_value)]),
    Change::EnglishWord{key,before,after}=>json!(["e",key,option_value(before,english_value),option_value(after,english_value)]),Change::LastWord{before,after}=>json!(["l",before,after])}}
fn array(v:&Value)->Result<&Vec<Value>>{v.as_array().ok_or_else(||anyhow!("学习数据需要数组"))}
fn row(v:&Value,n:usize)->Result<&[Value]>{let r=array(v)?;if r.len()!=n{bail!("学习数据列数错误");}Ok(r)}
fn text(v:&Value)->Result<&str>{let s=v.as_str().ok_or_else(||anyhow!("学习数据需要文本"))?;if s.len()>16*1024{bail!("学习文本超过16KiB");}Ok(s)}
fn uint(v:&Value)->Result<u64>{v.as_u64().ok_or_else(||anyhow!("学习数据需要非负整数"))}
fn boolean(v:&Value)->Result<bool>{v.as_bool().ok_or_else(||anyhow!("学习数据需要布尔值"))}
fn number(v:&Value)->Result<f64>{let f=v.as_f64().ok_or_else(||anyhow!("学习数据需要数字"))?;if !f.is_finite()||f<0.0{bail!("学习热度或频率不合法");}Ok(f)}
fn parse_heat(v:&Value)->Result<HistoryEntry>{let r=row(v,2)?;Ok(HistoryEntry{count:number(&r[0])?,last_used_ms:uint(&r[1])?})}
fn parse_new(v:&Value)->Result<NewWord>{let r=row(v,2)?;Ok(NewWord{pinyin:text(&r[0])?.into(),at_ms:uint(&r[1])?})}
fn parse_english(v:&Value)->Result<EnglishWord>{let r=row(v,3)?;Ok(EnglishWord{text:text(&r[0])?.into(),entry:parse_heat(&r[1])?,learned:boolean(&r[2])?})}
fn optional<T>(v:&Value,parse:impl FnOnce(&Value)->Result<T>)->Result<Option<T>>{if v.is_null(){Ok(None)}else{parse(v).map(Some)}}
fn user_tuple(v:&Value)->Result<(String,f64)>{let r=row(v,2)?;Ok((text(&r[0])?.into(),number(&r[1])?))}
fn parse_change(v:&Value)->Result<Change>{let r=array(v)?;let kind=text(r.first().context("学习事件为空")?)?;Ok(match kind{
    "w" if r.len()==4=>Change::Word{word:text(&r[1])?.into(),before:optional(&r[2],parse_heat)?,after:optional(&r[3],parse_heat)?},
    "p" if r.len()==5=>Change::Pair{prev:text(&r[1])?.into(),cur:text(&r[2])?.into(),before:optional(&r[3],parse_heat)?,after:optional(&r[4],parse_heat)?},
    "u" if r.len()==4=>Change::UserWord{word:text(&r[1])?.into(),before:optional(&r[2],user_tuple)?,after:optional(&r[3],user_tuple)?},
    "n" if r.len()==4=>Change::NewWord{word:text(&r[1])?.into(),before:optional(&r[2],parse_new)?,after:optional(&r[3],parse_new)?},
    "e" if r.len()==4=>Change::EnglishWord{key:text(&r[1])?.into(),before:optional(&r[2],parse_english)?,after:optional(&r[3],parse_english)?},_=>bail!("学习事件格式不合法")})}
fn snapshot_value(s:&Snapshot)->Value{json!({
    "user":s.user.iter().map(|(w,u)|json!([w,u.pinyin,u.frequency,u.automatic])).collect::<Vec<_>>(),
    "words":s.words.iter().map(|(w,e)|json!([w,heat_value(*e)])).collect::<Vec<_>>(),
    "pairs":s.pairs.iter().map(|((p,c),e)|json!([p,c,heat_value(*e)])).collect::<Vec<_>>(),
    "new":s.new_words.iter().map(|(w,e)|json!([w,new_value(e)])).collect::<Vec<_>>(),
    "forgotten":s.forgotten.iter().map(|(w,a)|json!([w,a])).collect::<Vec<_>>(),
    "english":s.english.iter().map(|(w,e)|json!([w,english_value(e)])).collect::<Vec<_>>()})}
fn parse_snapshot(v:&Value)->Result<Snapshot>{
    let mut s=Snapshot::default();
    for v in array(&v["user"])?{let r=row(v,4)?;let pinyin=text(&r[1])?;crate::lexicon::parse_pinyin_keys(pinyin)?;s.user.insert(text(&r[0])?.into(),UserWord{pinyin:pinyin.into(),frequency:number(&r[2])?,automatic:boolean(&r[3])?});}
    for v in array(&v["words"])?{let r=row(v,2)?;s.words.insert(text(&r[0])?.into(),parse_heat(&r[1])?);}
    for v in array(&v["pairs"])?{let r=row(v,3)?;s.pairs.insert((text(&r[0])?.into(),text(&r[1])?.into()),parse_heat(&r[2])?);}
    for v in array(&v["new"])?{let r=row(v,2)?;s.new_words.insert(text(&r[0])?.into(),parse_new(&r[1])?);}
    for v in array(&v["forgotten"])?{let r=row(v,2)?;let word=text(&r[0])?;let key=learn::english_word_key(word).unwrap_or_else(||word.to_string());let at=uint(&r[1])?;let old=s.forgotten.entry(key).or_insert(at);*old=(*old).max(at);}
    for v in array(&v["english"])?{let r=row(v,2)?;s.english.insert(text(&r[0])?.into(),parse_english(&r[1])?);}Ok(s)
}
fn read_limited(path:&Path)->Result<Option<Vec<u8>>>{
    let file=match File::open(path){Ok(file)=>file,Err(e)if e.kind()==std::io::ErrorKind::NotFound=>return Ok(None),Err(e)=>return Err(e).with_context(||format!("读取 {}",path.display()))};
    let mut data=Vec::new();file.take((MAX_BYTES+1)as u64).read_to_end(&mut data).with_context(||format!("读取 {}",path.display()))?;if data.len()>MAX_BYTES{bail!("学习文件超过32MiB，未覆盖原文件");}Ok(Some(data))
}
fn read_state(directory:&Path)->Result<State>{
    if let Some(data)=read_limited(&directory.join(CANONICAL))?{return State::decode(&data);}
    let mut state=State::default();
    if let Some(data)=read_limited(&directory.join("user.tsv"))?{
        let text=std::str::from_utf8(&data).context("旧用户词库不是有效UTF8，未覆盖")?;
        for line in text.lines().filter(|l|!l.trim().is_empty()&&!l.starts_with('#')){
            let r=line.trim_end_matches('\r').split('\t').collect::<Vec<_>>();if !(r.len()==2||r.len()==3)||r[1].is_empty(){bail!("旧用户词库存在坏行，未覆盖");}
            crate::lexicon::parse_pinyin_keys(r[0]).context("旧用户词库拼音不合法，未覆盖")?;
            let frequency=if r.len()==3{r[2].parse::<f64>()?}else{1000.0};if !frequency.is_finite()||frequency<0.0{bail!("旧用户词频不合法，未覆盖");}
            state.snapshot.user.insert(r[1].into(),UserWord{pinyin:r[0].into(),frequency,automatic:false});
        }
    }
    if let Some(data)=read_limited(&directory.join("history.tsv"))?{
        let text=std::str::from_utf8(&data).context("旧输入习惯不是有效UTF8，未覆盖")?;
        for line in text.lines().filter(|l|!l.trim().is_empty()&&!l.starts_with('#')){
            let r=line.trim_end_matches('\r').split('\t').collect::<Vec<_>>();
            let heat=|count:&str,at:&str|->Result<HistoryEntry>{let e=HistoryEntry{count:count.parse()?,last_used_ms:at.parse()?};if !e.count.is_finite()||e.count<0.0{bail!("旧输入习惯热度无效");}Ok(e)};
            match r.as_slice(){
                ["w",w,c,t]if !w.is_empty()=>{state.snapshot.words.insert((*w).into(),heat(c,t)?);},
                ["p",p,c,n,t]if !p.is_empty()&&!c.is_empty()=>{state.snapshot.pairs.insert(((*p).into(),(*c).into()),heat(n,t)?);},
                ["n",w,p,t]if !w.is_empty()&&!p.is_empty()=>{state.snapshot.new_words.insert((*w).into(),NewWord{pinyin:(*p).into(),at_ms:t.parse()?});},
                ["f",w,t]if !w.is_empty()=>{state.snapshot.forgotten.insert((*w).into(),t.parse()?);},
                ["e",w,c,t,l]if *l=="0"||*l=="1"=>{let key=learn::english_word_key(w).context("旧英文习惯格式无效")?;state.snapshot.english.insert(key,EnglishWord{text:(*w).into(),entry:heat(c,t)?,learned:*l=="1"});},
                _=>bail!("旧输入习惯存在坏行，未覆盖"),
            }
        }
    }
    state.snapshot.words.retain(|word,_|!private_history_word(word));
    state.snapshot.pairs.retain(|(previous,current),_|!private_history_word(previous)&&!private_history_word(current));
    state.snapshot.new_words.retain(|word,_|!private_history_word(word));
    let forgotten=state.snapshot.forgotten.clone();for(word,at)in forgotten{state.forget(&word,at);}Ok(state)
}
fn atomic_write(path:&Path,data:&[u8])->Result<()>{
    let name=path.file_name().context("学习文件没有名称")?.to_string_lossy();let temporary=path.with_file_name(format!(".{name}.learning.tmp"));
    let result=(||->Result<()>{let mut file=OpenOptions::new().create(true).write(true).truncate(true).open(&temporary)?;file.write_all(data)?;file.sync_all()?;drop(file);std::fs::rename(&temporary,path)?;#[cfg(unix)]File::open(path.parent().unwrap_or_else(||Path::new(".")))?.sync_all()?;Ok(())})();
    if result.is_err(){let _=std::fs::remove_file(&temporary);}result.with_context(||format!("原子写入 {}",path.display()))
}
fn legacy_text(snapshot:&Snapshot)->(String,String){
    let user=crate::lexicon::user_dict_text(&snapshot.user.iter().map(|(w,u)|(u.pinyin.clone(),w.clone(),u.frequency)).collect::<Vec<_>>());
    let words=snapshot.words.iter().map(|(w,e)|(w.clone(),*e)).collect();let mut pairs=learn::UserPairs::default();for((p,c),e)in &snapshot.pairs{pairs.set(p,c,Some(*e));}
    let new_words=snapshot.new_words.iter().map(|(w,e)|(w.clone(),e.clone())).collect();let forgotten=snapshot.forgotten.iter().map(|(w,t)|(w.clone(),*t)).collect();let english=snapshot.english.iter().map(|(w,e)|(w.clone(),e.clone())).collect();
    (user,learn::history_text_with(&words,&pairs,&new_words,&forgotten,&english,crate::now_ms()))
}
fn export_legacy(directory:&Path,snapshot:&Snapshot)->Result<()>{let(user,history)=legacy_text(snapshot);atomic_write(&directory.join("user.tsv"),user.as_bytes())?;atomic_write(&directory.join("history.tsv"),history.as_bytes())?;Ok(())}
fn export_legacy_if_needed(directory:&Path,snapshot:&Snapshot)->Result<()>{let(user,history)=legacy_text(snapshot);for(name,text)in[("user.tsv",user),("history.tsv",history)]{if read_limited(&directory.join(name))?.as_deref()!=Some(text.as_bytes()){atomic_write(&directory.join(name),text.as_bytes())?;}}Ok(())}
struct FileLock{file:File}
impl FileLock{fn open(path:&Path,nonblocking:bool)->Result<Self>{let file=OpenOptions::new().read(true).write(true).create(true).open(path)?;lock_file(&file,nonblocking)?;Ok(Self{file})}}
impl Drop for FileLock{fn drop(&mut self){unlock_file(&self.file);}}
#[cfg(unix)]
fn lock_file(file:&File,nonblocking:bool)->std::io::Result<()>{use std::os::fd::AsRawFd;let flags=libc::LOCK_EX|if nonblocking{libc::LOCK_NB}else{0};if unsafe{libc::flock(file.as_raw_fd(),flags)}==0{Ok(())}else{Err(std::io::Error::last_os_error())}}
#[cfg(unix)]
fn unlock_file(file:&File){use std::os::fd::AsRawFd;unsafe{libc::flock(file.as_raw_fd(),libc::LOCK_UN);}}
#[cfg(unix)]
fn lock_busy(error:&std::io::Error)->bool{error.kind()==std::io::ErrorKind::WouldBlock}
#[cfg(windows)]
#[repr(C)]
struct Overlapped{internal:usize,internal_high:usize,offset:u32,offset_high:u32,event:*mut std::ffi::c_void}
#[cfg(windows)]
#[link(name="kernel32")]
extern "system"{fn LockFileEx(file:*mut std::ffi::c_void,flags:u32,reserved:u32,low:u32,high:u32,overlapped:*mut Overlapped)->i32;fn UnlockFileEx(file:*mut std::ffi::c_void,reserved:u32,low:u32,high:u32,overlapped:*mut Overlapped)->i32;}
#[cfg(windows)]
fn lock_file(file:&File,nonblocking:bool)->std::io::Result<()>{use std::os::windows::io::AsRawHandle;let mut overlapped:Overlapped=unsafe{std::mem::zeroed()};if unsafe{LockFileEx(file.as_raw_handle(),2|if nonblocking{1}else{0},0,1,0,&mut overlapped)}!=0{Ok(())}else{Err(std::io::Error::last_os_error())}}
#[cfg(windows)]
fn unlock_file(file:&File){use std::os::windows::io::AsRawHandle;let mut overlapped:Overlapped=unsafe{std::mem::zeroed()};unsafe{UnlockFileEx(file.as_raw_handle(),0,1,0,&mut overlapped);}}
#[cfg(windows)]
fn lock_busy(error:&std::io::Error)->bool{error.raw_os_error()==Some(33)}

#[cfg(test)]
mod tests {
    use super::*;
    use std::sync::atomic::{AtomicUsize,Ordering};
    static NEXT:AtomicUsize=AtomicUsize::new(0);
    struct Directory(std::path::PathBuf);
    impl Directory {fn new()->Self{let p=std::env::temp_dir().join(format!("wowtype-learning-v1-{}-{}",std::process::id(),NEXT.fetch_add(1,Ordering::Relaxed)));std::fs::create_dir_all(&p).unwrap();Self(p)}}
    impl Drop for Directory {fn drop(&mut self){let _=std::fs::remove_dir_all(&self.0);}}
    fn bump(sequence:u64,word:&str,at:u64)->Event{Event{sequence,operation:Operation::Change(Change::Word{word:word.into(),before:None,after:Some(HistoryEntry{count:1.0,last_used_ms:at})})}}
    fn transaction(directory:&Path,actor:&Actor,events:&[Event])->Result<State>{let _lock=FileLock::open(&directory.join("learning.lock"),false)?;let mut state=read_state(directory)?;state.apply(actor.slot,actor.epoch,events)?;state.generation+=1;atomic_write(&directory.join(CANONICAL),&state.encode()?)?;Ok(state)}
    #[test]
    fn same_word_deltas_and_repeated_prefix_are_idempotent(){
        let directory=Directory::new();let a=acquire_actor(&directory.0).unwrap();let b=acquire_actor(&directory.0).unwrap();let at=crate::now_ms();
        transaction(&directory.0,&a,&[bump(1,"名字",at)]).unwrap();transaction(&directory.0,&b,&[bump(1,"名字",at)]).unwrap();
        let state=transaction(&directory.0,&a,&[bump(1,"名字",at),bump(2,"名字",at)]).unwrap();assert_eq!(state.snapshot.words["名字"].count,3.0);
        let again=transaction(&directory.0,&a,&[bump(1,"名字",at),bump(2,"名字",at)]).unwrap();assert_eq!(again.snapshot.words["名字"].count,3.0);
    }
    #[test]
    fn concurrent_transactions_keep_distinct_and_same_words(){
        let directory=Directory::new();let a=acquire_actor(&directory.0).unwrap();let b=acquire_actor(&directory.0).unwrap();let at=crate::now_ms();let barrier=Arc::new(std::sync::Barrier::new(2));
        std::thread::scope(|scope|{for(actor,word)in[(&a,"甲"),(&b,"乙")]{let barrier=barrier.clone();let path=&directory.0;scope.spawn(move||{barrier.wait();transaction(path,actor,&[bump(1,word,at),bump(2,"同词",at)]).unwrap();});}});
        let state=read_state(&directory.0).unwrap();assert_eq!(state.snapshot.words["甲"].count,1.0);assert_eq!(state.snapshot.words["乙"].count,1.0);assert_eq!(state.snapshot.words["同词"].count,2.0);
    }
    #[test]
    fn failed_atomic_write_retains_receipt_for_safe_retry(){
        let directory=Directory::new();let actor=acquire_actor(&directory.0).unwrap();let at=crate::now_ms();transaction(&directory.0,&actor,&[bump(1,"保留",at)]).unwrap();let old=std::fs::read(directory.0.join(CANONICAL)).unwrap();
        let temporary=directory.0.join(format!(".{CANONICAL}.learning.tmp"));std::fs::create_dir(&temporary).unwrap();assert!(transaction(&directory.0,&actor,&[bump(2,"保留",at)]).is_err());assert_eq!(std::fs::read(directory.0.join(CANONICAL)).unwrap(),old);
        std::fs::remove_dir(&temporary).unwrap();let state=transaction(&directory.0,&actor,&[bump(2,"保留",at)]).unwrap();assert_eq!(state.snapshot.words["保留"].count,2.0);
    }
    #[test]
    fn damaged_or_unreadable_canonical_never_falls_back_to_legacy(){
        let directory=Directory::new();std::fs::write(directory.0.join("user.tsv"),"ni hao\t你好\t3000\n").unwrap();let path=directory.0.join(CANONICAL);std::fs::write(&path,b"{broken").unwrap();assert!(read_state(&directory.0).is_err());assert_eq!(std::fs::read(&path).unwrap(),b"{broken");
        std::fs::remove_file(&path).unwrap();std::fs::create_dir(&path).unwrap();assert!(read_state(&directory.0).is_err());assert!(path.is_dir());
    }
    #[test]
    fn malformed_legacy_does_not_create_canonical(){
        let directory=Directory::new();let path=directory.0.join("history.tsv");std::fs::write(&path,b"w\tbad\tnot-a-number\t7\n").unwrap();assert!(read_state(&directory.0).is_err());assert!(!directory.0.join(CANONICAL).exists());assert_eq!(std::fs::read(path).unwrap(),b"w\tbad\tnot-a-number\t7\n");
    }
    #[test]
    fn export_failure_does_not_undo_canonical_receipt(){
        let directory=Directory::new();let actor=acquire_actor(&directory.0).unwrap();let at=crate::now_ms();let state=transaction(&directory.0,&actor,&[bump(1,"名字",at)]).unwrap();std::fs::create_dir(directory.0.join("history.tsv")).unwrap();assert!(export_legacy(&directory.0,&state.snapshot).is_err());
        let state=transaction(&directory.0,&actor,&[bump(1,"名字",at)]).unwrap();assert_eq!(state.snapshot.words["名字"].count,1.0);std::fs::remove_dir(directory.0.join("history.tsv")).unwrap();export_legacy_if_needed(&directory.0,&state.snapshot).unwrap();assert!(std::fs::read_to_string(directory.0.join("history.tsv")).unwrap().contains("名字"));
    }
    #[test]
    fn undo_subtracts_only_local_delta_and_forget_blocks_old_revival(){
        let mut state=State::default();let at=crate::now_ms();state.apply(0,1,&[bump(1,"名字",at)]).unwrap();state.apply(1,1,&[bump(1,"名字",at)]).unwrap();state.apply(0,1,&[Event{sequence:2,operation:Operation::Undo(1)}]).unwrap();assert_eq!(state.snapshot.words["名字"].count,1.0);
        state.apply(0,1,&[Event{sequence:3,operation:Operation::Forget("名字".into(),at+1)}]).unwrap();state.apply(1,1,&[bump(2,"名字",at)]).unwrap();assert!(!state.snapshot.words.contains_key("名字"));
        state.apply(1,1,&[bump(3,"名字",at+2)]).unwrap();assert_eq!(state.snapshot.words["名字"].count,1.0);
    }
    #[test]
    fn receipts_and_actor_files_are_bounded_and_created_on_demand(){
        let directory=Directory::new();let first=acquire_actor(&directory.0).unwrap();assert!(!directory.0.join("learning.lease.01").exists());let mut leases=vec![first];for _ in 1..ACTORS{leases.push(acquire_actor(&directory.0).unwrap());}assert!(acquire_actor(&directory.0).is_err());drop(leases);assert!(acquire_actor(&directory.0).is_ok());assert_eq!(State::default().receipts.len(),64);
    }
    #[test]
    fn state_roundtrip_preserves_full_heat_precision(){let mut state=State::default();state.snapshot.words.insert("名字".into(),HistoryEntry{count:1.1234567890123,last_used_ms:crate::now_ms()});let read=State::decode(&state.encode().unwrap()).unwrap();assert_eq!(read.snapshot,state.snapshot);}
    #[test]
    fn cross_process_child() {
        let Some(directory) = std::env::var_os("WOWTYPE_LEARNING_TEST_CHILD_DIRECTORY") else { return; };
        let word = std::env::var("WOWTYPE_LEARNING_TEST_CHILD_WORD").unwrap();
        let directory = std::path::PathBuf::from(directory);
        let lexicon: Arc<dyn crate::lexicon::Lexicon> = Arc::new(crate::lexicon::MemoryLexicon::from_tsv_str("ni hao\t你好\t1000\n").unwrap());
        let lm: Arc<dyn crate::lm::LanguageModel> = Arc::new(crate::lm::BigramLm::default());
        let engine = crate::Engine::new(lexicon, lm);
        engine.start_learning_store(&directory).unwrap();
        std::fs::write(directory.join(format!("ready-{word}")), b"ready").unwrap();
        let deadline = Instant::now() + Duration::from_secs(5);
        while !directory.join("go").exists() { assert!(Instant::now() < deadline); std::thread::sleep(Duration::from_millis(5)); }
        for _ in 0..20 { engine.record_selection(&word); engine.record_selection("跨进程同词"); }
        engine.save_learning().unwrap();
    }
    #[test]
    fn two_real_processes_merge_engine_events() {
        let directory = Directory::new();
        let mut children = Vec::new();
        for word in ["进程甲", "进程乙"] {
            children.push(std::process::Command::new(std::env::current_exe().unwrap())
                .args(["--exact", "learning_store::tests::cross_process_child", "--nocapture"])
                .env("WOWTYPE_LEARNING_TEST_CHILD_DIRECTORY", &directory.0)
                .env("WOWTYPE_LEARNING_TEST_CHILD_WORD", word)
                .stdout(std::process::Stdio::null()).spawn().unwrap());
        }
        let deadline = Instant::now() + Duration::from_secs(5);
        while !directory.0.join("ready-进程甲").exists() || !directory.0.join("ready-进程乙").exists() {
            assert!(Instant::now() < deadline); std::thread::sleep(Duration::from_millis(5));
        }
        std::fs::write(directory.0.join("go"), b"go").unwrap();
        for mut child in children { assert!(child.wait().unwrap().success()); }
        let state = read_state(&directory.0).unwrap();
        assert_eq!(state.snapshot.words["进程甲"].count.round(), 20.0);
        assert_eq!(state.snapshot.words["进程乙"].count.round(), 20.0);
        assert_eq!(state.snapshot.words["跨进程同词"].count.round(), 40.0);
    }

    #[test]
    fn metadata_undo_restores_predecessor_for_repeated_name_learning(){
        let mut state=State::default();let at=crate::now_ms();
        state.apply(0,1,&[bump(1,"沈知予",at),Event{sequence:2,operation:Operation::Pinyin("沈知予".into(),"shen zhi yu".into(),3.0,true,at)},bump(3,"沈知予",at),Event{sequence:4,operation:Operation::Pinyin("沈知予".into(),"shen zhi yu".into(),3.0,true,at)}]).unwrap();
        assert!(state.snapshot.user.contains_key("沈知予"));assert!(!state.snapshot.new_words.contains_key("沈知予"));
        state.apply(0,1,&[Event{sequence:5,operation:Operation::Undo(4)},Event{sequence:6,operation:Operation::Undo(3)}]).unwrap();
        assert!(!state.snapshot.user.contains_key("沈知予"));assert!(state.snapshot.new_words.contains_key("沈知予"));assert_eq!(state.snapshot.words["沈知予"].count,1.0);
        state.apply(0,1,&[Event{sequence:7,operation:Operation::Undo(2)},Event{sequence:8,operation:Operation::Undo(1)}]).unwrap();
        assert!(!state.snapshot.new_words.contains_key("沈知予"));assert!(!state.snapshot.words.contains_key("沈知予"));
    }
    #[test]
    fn late_auto_metadata_after_forget_cannot_restore_old_frequency(){
        let mut state=State::default();let at=crate::now_ms();
        state.apply(0,1,&[bump(1,"名字",at)]).unwrap();
        state.apply(1,1,&[Event{sequence:1,operation:Operation::Forget("名字".into(),at+1)},bump(2,"名字",at+2)]).unwrap();
        state.apply(0,1,&[Event{sequence:2,operation:Operation::Change(Change::UserWord{word:"名字".into(),before:None,after:Some(("ming zi".into(),50_000.0))})},Event{sequence:3,operation:Operation::Pinyin("名字".into(),"ming zi".into(),3.0,false,at)}]).unwrap();
        assert_eq!(state.snapshot.words["名字"].count,1.0);assert!(!state.snapshot.user.contains_key("名字"));
    }
    #[test]
    fn pending_name_after_forget_can_be_consumed_and_expired_name_is_not_confirmed(){
        let mut state=State::default();let at=crate::now_ms();
        state.apply(0,1,&[Event{sequence:1,operation:Operation::Forget("周知远".into(),at)},bump(2,"周知远",at+1),Event{sequence:3,operation:Operation::Pinyin("周知远".into(),"zhou zhi yuan".into(),3.0,true,at+1)},bump(4,"周知远",at+2),Event{sequence:5,operation:Operation::Pinyin("周知远".into(),"zhou zhi yuan".into(),3.0,false,at+2)}]).unwrap();
        assert!(state.snapshot.user.contains_key("周知远"));assert!(!state.snapshot.new_words.contains_key("周知远"));
        let later=at+learn::NEW_WORD_TTL_MS+1;
        state.apply(1,1,&[bump(1,"林清禾",at),Event{sequence:2,operation:Operation::Pinyin("林清禾".into(),"lin qing he".into(),3.0,true,at)},bump(3,"林清禾",later),Event{sequence:4,operation:Operation::Pinyin("林清禾".into(),"lin qing he".into(),3.0,false,later)}]).unwrap();
        assert!(!state.snapshot.user.contains_key("林清禾"));
    }
    #[test]
    fn reverse_arrival_confirms_name_and_does_not_rewind_pending_time(){
        let mut state=State::default();let at=crate::now_ms();
        state.apply(0,1,&[bump(1,"沈知予",at+1),Event{sequence:2,operation:Operation::Pinyin("沈知予".into(),"shen zhi yu".into(),3.0,true,at+1)}]).unwrap();
        assert!(state.snapshot.new_words.contains_key("沈知予"));assert!(!state.snapshot.user.contains_key("沈知予"));
        state.apply(1,1,&[bump(1,"沈知予",at),Event{sequence:2,operation:Operation::Pinyin("沈知予".into(),"shen zhi yu".into(),3.0,true,at)}]).unwrap();
        assert!(state.snapshot.user.contains_key("沈知予"));assert!(!state.snapshot.new_words.contains_key("沈知予"));assert_eq!(state.snapshot.words["沈知予"].count.round(),2.0);
        let newest=at+learn::NEW_WORD_TTL_MS+2;
        state.apply(0,1,&[bump(3,"林清禾",newest),Event{sequence:4,operation:Operation::Pinyin("林清禾".into(),"lin qing he".into(),3.0,true,newest)}]).unwrap();
        state.apply(1,1,&[bump(3,"林清禾",at),Event{sequence:4,operation:Operation::Pinyin("林清禾".into(),"lin qing he".into(),3.0,true,at)}]).unwrap();
        assert_eq!(state.snapshot.new_words["林清禾"].at_ms,newest);assert!(!state.snapshot.user.contains_key("林清禾"));
    }
    #[test]
    fn english_forget_rejects_late_alternative_capitalization(){
        let mut state=State::default();let at=crate::now_ms();
        let english=|sequence,text:&str,time|Event{sequence,operation:Operation::English(Change::EnglishWord{key:"verah".into(),before:None,after:Some(EnglishWord{text:text.into(),entry:HistoryEntry{count:1.0,last_used_ms:time},learned:false})},3.0)};
        state.apply(0,1,&[english(1,"Verah",at)]).unwrap();
        state.apply(1,1,&[Event{sequence:1,operation:Operation::Forget("Verah".into(),at+1)}]).unwrap();
        state.apply(0,1,&[english(2,"VERAH",at)]).unwrap();
        assert!(!state.snapshot.english.contains_key("verah"));assert_eq!(state.snapshot.forgotten.get("verah"),Some(&(at+1)));
        state.apply(0,1,&[english(3,"vErAh",at+2)]).unwrap();assert_eq!(state.snapshot.english["verah"].entry.count,1.0);
    }
    #[test]
    fn forget_barrier_blocks_old_user_metadata_undo_after_new_learning(){
        let mut state=State::default();let at=crate::now_ms();let mut events=Vec::new();
        for i in 0..5{events.push(bump(2*i+1,"名字",at));events.push(Event{sequence:2*i+2,operation:Operation::Pinyin("名字".into(),"ming zi".into(),3.0,false,at)});}
        state.apply(0,1,&events).unwrap();assert_eq!(state.snapshot.user["名字"].frequency,5000.0);
        state.apply(1,1,&[bump(1,"名字",at),Event{sequence:2,operation:Operation::Pinyin("名字".into(),"ming zi".into(),3.0,false,at)}]).unwrap();assert_eq!(state.snapshot.user["名字"].frequency,6000.0);
        state.apply(2,1,&[Event{sequence:1,operation:Operation::Forget("名字".into(),at+1)}]).unwrap();
        assert!(!state.versions.contains_key("u\0名字"));assert!(!state.snapshot.user.contains_key("名字"));
        state.apply(3,1,&[bump(1,"名字",at+2)]).unwrap();
        state.apply(1,1,&[Event{sequence:3,operation:Operation::Undo(2)},Event{sequence:4,operation:Operation::Undo(1)}]).unwrap();
        assert_eq!(state.snapshot.words["名字"].count,1.0);assert!(!state.snapshot.user.contains_key("名字"));
    }
    #[test]
    fn forget_barrier_clears_old_versions_and_preserves_newer_records(){
        let mut state=State::default();let at=crate::now_ms();
        let english=|sequence,text:&str,time|Event{sequence,operation:Operation::English(Change::EnglishWord{key:"verah".into(),before:None,after:Some(EnglishWord{text:text.into(),entry:HistoryEntry{count:1.0,last_used_ms:time},learned:false})},3.0)};
        state.apply(0,1,&[bump(1,"候选词",at),Event{sequence:2,operation:Operation::Pinyin("候选词".into(),"hou xuan ci".into(),3.0,true,at)},english(3,"Verah",at),bump(4,"新词",at),Event{sequence:5,operation:Operation::Pinyin("新词".into(),"xin ci".into(),1.0,false,at)}]).unwrap();
        state.apply(1,1,&[Event{sequence:1,operation:Operation::Forget("候选词".into(),at+1)},Event{sequence:2,operation:Operation::Forget("vErAh".into(),at+1)},Event{sequence:3,operation:Operation::Forget("新词".into(),at+1)}]).unwrap();
        for key in ["n\0候选词","e\0verah","u\0新词"]{assert!(!state.versions.contains_key(key));}
        state.apply(0,1,&[bump(6,"候选词",at+2),Event{sequence:7,operation:Operation::Pinyin("候选词".into(),"hou xuan ci".into(),3.0,true,at+2)},english(8,"VERAH",at+2),bump(9,"新词",at+2),Event{sequence:10,operation:Operation::Pinyin("新词".into(),"xin ci".into(),1.0,false,at+2)}]).unwrap();
        let before=state.versions.clone();
        state.apply(1,1,&[Event{sequence:4,operation:Operation::Forget("候选词".into(),at+1)},Event{sequence:5,operation:Operation::Forget("Verah".into(),at+1)},Event{sequence:6,operation:Operation::Forget("新词".into(),at+1)}]).unwrap();
        assert_eq!(state.snapshot.new_words["候选词"].at_ms,at+2);assert_eq!(state.snapshot.english["verah"].entry.last_used_ms,at+2);assert!(state.snapshot.user.contains_key("新词"));
        for key in ["n\0候选词","e\0verah","u\0新词"]{assert_eq!(state.versions.get(key),before.get(key));assert!(state.versions.contains_key(key));}
    }
    #[test]
    fn raw_ascii_history_does_not_enter_canonical() {
        let mut state=State::default();
        state.apply(0,1,&[bump(1,"rawTerminalPassword",crate::now_ms())]).unwrap();
        assert!(state.snapshot.words.is_empty());
        assert!(!String::from_utf8(state.encode().unwrap()).unwrap().contains("rawTerminalPassword"));
    }

}
