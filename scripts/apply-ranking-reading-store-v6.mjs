// Run after prepare-final-v5.sh, before the v6 lib-side fixes. No lib.rs edits.
// Product code is exact-stage materialized; real tests live beside learning_store.
import { edit } from './preview-edit.mjs';
const rust = String.raw;
if (process.argv.length !== 2) throw new Error('Usage: node scripts/apply-ranking-reading-store-v6.mjs');

edit('core/src/learn.rs', s => {
  s.replace('    PersonalPick { word: String, at_ms: u64, undo: bool },', rust`    PersonalPick { word: String, at_ms: u64, undo: bool },
    /// One atomic confirmed pick for exactly this full pinyin reading.
    ReadingPick { word: String, pinyin: String, at_ms: u64, undo: bool },`);
});

edit('core/src/learning_store.rs', s => {
  s.replace('use crate::{personal_picks, HistoryEntry};', 'use crate::{personal_picks, personal_readings, HistoryEntry};');
  s.replace('const PRE_FREQUENCY_BACKUP: &str = "learning.before-frequency.json";', 'const PRE_FREQUENCY_BACKUP: &str = "learning.before-frequency.json";\nconst PRE_READING_BACKUP: &str = "learning.before-reading-frequency.json";\nconst PRE_READING_LATEST_BACKUP: &str = "learning.before-reading-frequency.latest.json";');
  s.replace('    pub(crate) personal_picks: personal_picks::Picks,', rust`    pub(crate) personal_picks: personal_picks::Picks,
    pub(crate) reading_picks: personal_readings::Readings,
    /// Derived evidence only; imported automatic=false TSV rows have no stamp.
    pub(crate) manual_words: BTreeSet<String>,`);
  s.replace('struct State { generation: u64, frequency_format: bool, snapshot:', 'struct State { generation: u64, frequency_format: bool, reading_format: bool, snapshot:');
  s.replace('Self {generation:0,frequency_format:false,snapshot:', 'Self {generation:0,frequency_format:false,reading_format:false,snapshot:');

  s.replace('struct Shared { memory:Mutex<Memory>,wake:Condvar,finished:Condvar }', rust`struct Shared {
    memory:Mutex<Memory>,wake:Condvar,finished:Condvar,
    #[cfg(test)]
    v6_test_writer_gate:Mutex<()>,
}`);
  s.replace('    pub fn enabled(&self)->bool { self.shared.lock().enabled }', rust`    pub fn enabled(&self)->bool { self.shared.lock().enabled }
    /// Test-only transaction scheduling; never hold this while calling this
    /// store's wait/save. The old-binary peer has its own unmodified worker.
    #[cfg(test)]
    pub(crate) fn with_v6_test_writer_paused<T>(&self,body:impl FnOnce()->T)->T{
        let _gate=self.shared.v6_test_writer_gate.lock().unwrap_or_else(|error|error.into_inner());
        body()
    }`);
  s.replace('        let result=(||->Result<(State,u64,Option<String>)>{\n', rust`        let result=(||->Result<(State,u64,Option<String>)>{
            // Outermost test-only disk gate: acquired before learning.lock and
            // released on closure return, before memory acknowledgment/errors.
            #[cfg(test)]
            let _writer_gate=shared.v6_test_writer_gate.lock().unwrap_or_else(|error|error.into_inner());
`);
  s.replace(rust`            let backup=directory.join(PRE_FREQUENCY_BACKUP);
            let previous=if !state.frequency_format && events.iter().any(|event|matches!(&event.operation, Operation::Change(Change::PersonalPick{..}))) && !backup.try_exists()? {Some(state.encode()?)}else{None};`, rust`            let backup=directory.join(PRE_FREQUENCY_BACKUP);
            let previous=if !state.frequency_format && events.iter().any(|event|matches!(&event.operation, Operation::Change(Change::PersonalPick{..}))) && !backup.try_exists()? {Some(state.encode()?)}else{None};
            // Read the actual bytes under the writer lock, not a re-encoding.
            let reading_previous=if !state.reading_format && events.iter().any(|event|matches!(&event.operation,Operation::Change(Change::ReadingPick{..}))){
                Some(match read_limited(&directory.join(CANONICAL))?{Some(bytes)=>bytes,None=>state.encode()?})
            }else{None};`);
  s.replace(rust`            if changed && state.frequency_format {if let Some(previous)=previous{atomic_write(&backup,&previous)?;}}`, rust`            if changed && state.frequency_format {if let Some(previous)=previous{atomic_write(&backup,&previous)?;}}
            // First-attempt and current-attempt preimages precede publication and
            // acknowledgment. A failed attempt may be followed by an old v2 writer.
            if changed && state.reading_format {if let Some(previous)=reading_previous{preserve_pre_reading_backup(&directory,&previous)?;}}`);

  s.replace(rust`                            if let Change::UserWord{word,..}=change {if let Some(user)=self.snapshot.user.get_mut(&word){user.automatic=original.user_automatic;}}`, rust`                            if let Change::UserWord{word,..}=change {
                                if let Some(user)=self.snapshot.user.get_mut(&word){user.automatic=original.user_automatic;}
                                // Metadata before-values may predate peer picks of this
                                // reading. Refresh only restored automatic rows; never a
                                // genuine manual/imported false row or a stale undo target.
                                self.refresh_auto_frequency(&word);
                            }`);
  s.replace(rust`                Operation::Pinyin(word,pinyin,threshold,composed,at)=>{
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
                }`, rust`                Operation::Pinyin(word,pinyin,threshold,composed,at)=>{
                    let reading=personal_readings::canonical(pinyin);
                    let attributed=self.reading_format || self.snapshot.reading_picks.contains_key(word);
                    let heat=if attributed{personal_readings::count(&self.snapshot.reading_picks,word,pinyin)as f64}else{self.snapshot.words.get(word).map_or(0.0,|e|e.count)};
                    let forgotten=private_history_word(word)||self.snapshot.forgotten.get(word).is_some_and(|cutoff|*at<=*cutoff);
                    let pending=self.snapshot.new_words.get(word).cloned();
                    let same_reading=|other:&str|reading.is_some() && personal_readings::canonical(other)==reading;
                    let fresh_pending=pending.as_ref().is_some_and(|seen|same_reading(&seen.pinyin)&&at.abs_diff(seen.at_ms)<=learn::NEW_WORD_TTL_MS);
                    let existing=self.snapshot.user.get(word).is_some_and(|user|same_reading(&user.pinyin));
                    if !forgotten && reading.is_some() && !self.is_manual_word(word) {
                        // Legacy heat may maintain old metadata, never mint reading picks.
                        // Once v3 exists, only an actual pick of THIS reading can confirm it.
                        if (!attributed || heat>0.0) && (heat+0.01>=*threshold || fresh_pending || (*composed && existing)) {
                            if pending.is_some() {self.record_change(stamp,Change::NewWord{word:word.clone(),before:pending,after:None},None);}
                            let frequency=(1000.0*heat.round().max(1.0)).min(50_000.0);
                            self.record_change(stamp,Change::UserWord{word:word.clone(),before:None,after:Some((reading.unwrap(),frequency))},None);
                        } else if *composed && (!attributed || heat>0.0) && pending.as_ref().map_or(true,|seen|*at>seen.at_ms) {
                            self.record_change(stamp,Change::NewWord{word:word.clone(),before:pending,after:Some(NewWord{pinyin:reading.unwrap(),at_ms:*at})},None);
                        }
                    }
                }`);
  s.replace('        Ok(self.receipts[slot].through)\n    }\n    fn record_change', rust`        self.refresh_manual_words();
        Ok(self.receipts[slot].through)
    }
    fn valid_stamp(&self,stamp:Stamp)->bool{
        if stamp.slot>=ACTORS || stamp.epoch==0 || stamp.sequence==0{return false;}
        let receipt=&self.receipts[stamp.slot];
        stamp.epoch<receipt.epoch || (stamp.epoch==receipt.epoch && stamp.sequence<=receipt.through)
    }
    fn is_manual_word(&self,word:&str)->bool{
        self.snapshot.user.get(word).is_some_and(|user|!user.automatic) && self.versions.get(&format!("u\0{word}")).is_some_and(|stamp|self.valid_stamp(*stamp))
    }
    fn refresh_manual_words(&mut self){
        self.snapshot.manual_words=self.snapshot.user.keys().filter(|word|self.is_manual_word(word)).cloned().collect();
    }
    fn auto_frequency(&self,word:&str,pinyin:&str)->f64{
        if self.reading_format || self.snapshot.reading_picks.contains_key(word){
            // Zero matching picks is zero attributed authority, not a free pick.
            (personal_readings::count(&self.snapshot.reading_picks,word,pinyin)as f64*1000.0).min(50_000.0)
        }else{
            (self.snapshot.words.get(word).map_or(0.0,|entry|entry.count).round().max(1.0)*1000.0).min(50_000.0)
        }
    }
    fn refresh_auto_frequency(&mut self,word:&str){
        let frequency=self.snapshot.user.get(word).filter(|user|user.automatic).map(|user|self.auto_frequency(word,&user.pinyin));
        if let (Some(frequency),Some(user))=(frequency,self.snapshot.user.get_mut(word)){user.frequency=frequency;}
    }
    fn record_change`);
  s.replace(rust`                if let Some(user)=self.snapshot.user.get_mut(&word){if user.automatic{user.frequency=(after.map_or(0.0,|e|e.count).round().max(1.0)*1000.0).min(50_000.0);}}`, '                self.refresh_auto_frequency(&word);');
  s.replace(rust`            Change::PersonalPick{word,at_ms,undo}=>{`, rust`            Change::ReadingPick{word,pinyin,at_ms,undo}=>{
                if !personal_picks::eligible(&word) || self.snapshot.forgotten.get(&word).is_some_and(|cutoff|at_ms<=*cutoff){return None;}
                let pinyin=personal_readings::canonical(&pinyin)?;
                let picks=&mut self.snapshot.reading_picks;
                if undo{if !personal_readings::subtract(picks,&word,&pinyin){return None;}}
                else if !personal_readings::add(picks,&word,&pinyin){return None;}
                self.frequency_format=true;self.reading_format=true;
                self.refresh_auto_frequency(&word);
                Change::ReadingPick{word,pinyin,at_ms,undo}
            }
            Change::PersonalPick{word,at_ms,undo}=>{`);
  s.replace('            Change::UserWord{word,after,..}=>{\n                if !metadata_allowed{return None;}', '            Change::UserWord{word,after,..}=>{\n                if !metadata_allowed || (undo_target.is_none() && self.is_manual_word(&word)){return None;}');
  s.replace(rust`let frequency=if undo_target.is_none(){(self.snapshot.words.get(&word).map_or(0.0,|e|e.count).round().max(1.0)*1000.0).min(50_000.0)}else{frequency};`, 'let frequency=if undo_target.is_none(){self.auto_frequency(&word,&pinyin)}else{frequency};');
  s.replace('        self.snapshot.personal_picks.remove(word);', rust`        self.snapshot.personal_picks.remove(word);
        // Like legacy cumulative picks, aggregates have no per-pick clock: a late
        // forget clears the aggregate as well. The cutoff rejects late old deltas.
        self.snapshot.reading_picks.remove(word);
        for receipt in &mut self.receipts{receipt.undo.retain(|entry|!matches!(&entry.change,Change::ReadingPick{word:target,..}if target==word));}`);
  s.replace('    fn prune(&mut self){\n', rust`    fn prune(&mut self){
        let removed=personal_readings::prune(&mut self.snapshot.reading_picks);
        if !removed.is_empty(){for receipt in &mut self.receipts{receipt.undo.retain(|entry|match &entry.change{
            Change::ReadingPick{word,pinyin,..}=>!removed.contains(&(word.clone(),pinyin.clone())),_=>true,
        });}}
`);
  s.replace('"version":if self.frequency_format {2} else {1}', '"version":if self.reading_format {3} else if self.frequency_format {2} else {1}');
  s.replace('snapshot_value(&self.snapshot)', 'snapshot_value(&self.snapshot,self.reading_format)');
  s.replace('let version=uint(&value["version"])?;if !matches!(version,1|2){bail!("不支持的学习文件版本");}', 'let version=uint(&value["version"])?;if !matches!(version,1|2|3){bail!("不支持的学习文件版本");}');
  s.replace('frequency_format:version==2,snapshot:parse_snapshot(&value["snapshot"],version==2)?', 'frequency_format:version>=2,reading_format:version==3,snapshot:parse_snapshot(&value["snapshot"],version>=2,version==3)?');
  s.replace(rust`        for entry in array(&value["versions"])?{let r=row(entry,4)?;let slot=usize::try_from(uint(&r[1])?)?;if slot>=ACTORS{bail!("学习版本槽不合法");}state.versions.insert(text(&r[0])?.into(),Stamp{slot,epoch:uint(&r[2])?,sequence:uint(&r[3])?});}Ok(state)`, rust`        for entry in array(&value["versions"])?{
            let r=row(entry,4)?;let slot=usize::try_from(uint(&r[1])?)?;if slot>=ACTORS{bail!("学习版本槽不合法");}
            let stamp=Stamp{slot,epoch:uint(&r[2])?,sequence:uint(&r[3])?};
            if !state.valid_stamp(stamp) || state.versions.insert(text(&r[0])?.into(),stamp).is_some(){bail!("学习版本戳不合法或重复");}
        }
        for receipt in &state.receipts{
            if receipt.epoch==0 && (receipt.through!=0 || !receipt.undo.is_empty()){bail!("学习receipt版本不合法");}
            for entry in &receipt.undo{
                if entry.sequence==0 || entry.previous_version.is_some_and(|stamp|!state.valid_stamp(stamp)){bail!("学习undo版本戳不合法");}
                if matches!(&entry.change,Change::ReadingPick{..}) && (!state.reading_format || entry.user_automatic || entry.previous_version.is_some()){bail!("读音选词undo元数据不合法");}
            }
        }
        state.refresh_manual_words();Ok(state)`);
  s.replace('fn reverse(change:Change)->Change{match change{\n', 'fn reverse(change:Change)->Change{match change{\n    Change::ReadingPick{word,pinyin,at_ms,undo}=>Change::ReadingPick{word,pinyin,at_ms,undo:!undo},\n');
  s.replace('fn change_value(change:&Change)->Value{match change{\n', 'fn change_value(change:&Change)->Value{match change{\n    Change::ReadingPick{word,pinyin,at_ms,undo}=>json!(["reading_pick",word,pinyin,at_ms,undo]),\n');
  s.replace('    "pick" if r.len()==4=>Change::PersonalPick', rust`    "reading_pick" if r.len()==5=>{
        let word=text(&r[1])?;let pinyin=text(&r[2])?;
        if !personal_picks::eligible(word)||personal_readings::canonical(pinyin).as_deref()!=Some(pinyin){bail!("读音选词事件不合法");}
        Change::ReadingPick{word:word.into(),pinyin:pinyin.into(),at_ms:uint(&r[3])?,undo:boolean(&r[4])?}
    },
    "pick" if r.len()==4=>Change::PersonalPick`);
  s.replace('fn snapshot_value(s:&Snapshot)->Value{json!({', 'fn snapshot_value(s:&Snapshot,reading_format:bool)->Value{let mut value=json!({');
  s.replace(rust`    "english":s.english.iter().map(|(w,e)|json!([w,english_value(e)])).collect::<Vec<_>>()})}`, rust`    "english":s.english.iter().map(|(w,e)|json!([w,english_value(e)])).collect::<Vec<_>>()});
    if reading_format{value["reading_picks"]=json!(s.reading_picks.iter().flat_map(|(word,rows)|rows.iter().map(move |(pinyin,count)|json!([word,pinyin,count]))).collect::<Vec<_>>());}
    value
}`);
  s.replace('fn parse_snapshot(v:&Value, frequency_format:bool)->Result<Snapshot>{\n    let mut s=Snapshot::default();', rust`fn parse_snapshot(v:&Value, frequency_format:bool, reading_format:bool)->Result<Snapshot>{
    let mut s=Snapshot::default();
    if reading_format{
        let rows=array(&v["reading_picks"])?;
        if rows.len()>personal_readings::MAX_READINGS{bail!("累计读音选词超过容量");}
        for value in rows{
            let fields=row(value,3)?;let word=text(&fields[0])?;let pinyin=text(&fields[1])?;let count=uint(&fields[2])?;
            if !personal_picks::eligible(word)||count==0||personal_readings::canonical(pinyin).as_deref()!=Some(pinyin){bail!("累计读音选词记录不合法");}
            let readings=s.reading_picks.entry(word.to_owned()).or_default();
            if readings.insert(pinyin.to_owned(),count).is_some()||readings.len()>personal_readings::MAX_WORD_READINGS{bail!("累计读音选词重复或超过单词容量");}
        }
    }else if v.get("reading_picks").is_some(){bail!("旧版本不得包含读音选词记录");}`);
  s.replace('fn atomic_write(path:&Path,data:&[u8])->Result<()>{', rust`fn validate_pre_reading_bytes(bytes:&[u8])->Result<()>{
    if bytes.len()>MAX_BYTES{bail!("读音迁移备份超过32MiB，原权威文件未覆盖");}
    let backup=State::decode(bytes).context("读音迁移备份不是完整有效的旧学习状态")?;
    if backup.reading_format{bail!("读音迁移备份不是迁移前格式");}
    Ok(())
}
fn read_pre_reading_backup(path:&Path)->Result<Option<Vec<u8>>>{
    match std::fs::symlink_metadata(path){
        Ok(metadata)=>{
            if !metadata.file_type().is_file(){bail!("读音迁移备份不是普通文件，原权威文件未覆盖");}
            let bytes=read_limited(path)?.context("读音迁移备份在读取前消失")?;
            validate_pre_reading_bytes(&bytes)?;Ok(Some(bytes))
        }
        Err(error)if error.kind()==std::io::ErrorKind::NotFound=>Ok(None),
        Err(error)=>Err(error).context("检查读音迁移备份"),
    }
}
/// Called only under learning.lock before each pre-v3 -> v3 publication attempt.
/// The first file is immutable; latest is the exact current canonical preimage,
/// including any v2 commit made after an earlier failed publication. Neither is
/// an alternate authority or a fallback for a damaged canonical file.
fn preserve_pre_reading_backup(directory:&Path,previous:&[u8])->Result<()>{
    validate_pre_reading_bytes(previous)?;
    let first=directory.join(PRE_READING_BACKUP);let latest=directory.join(PRE_READING_LATEST_BACKUP);
    // Validate both existing files before writing either. A damaged latest is
    // not silently repaired, even when the current preimage is otherwise valid.
    let first_exists=read_pre_reading_backup(&first)?.is_some();
    let _latest=read_pre_reading_backup(&latest)?;
    if !first_exists{atomic_write(&first,previous)?;}
    // Always perform the atomic write so a latest write failure cannot publish
    // or acknowledge the event merely because its previous contents matched.
    atomic_write(&latest,previous)
}
fn atomic_write(path:&Path,data:&[u8])->Result<()>{`);
  s.replace('#[cfg(test)]\nmod tests {', '#[cfg(test)]\n#[path = "ranking_reading_store_v6_tests.rs"]\nmod ranking_reading_store_v6_tests;\n\n#[cfg(test)]\nmod tests {');
});
