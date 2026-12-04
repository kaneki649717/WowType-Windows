// Applied in the isolated cloud build after the previously tested preview patches.
import { edit } from './preview-edit.mjs';

edit('core/src/learn.rs', (s) => {
  s.replace('    /// 词搭配（p 行）。\n    Pair {', `    /// One confirmed word for cumulative ranking; undo reverses only this pick.
    PersonalPick { word: String, at_ms: u64, undo: bool },
    /// 词搭配（p 行）。
    Pair {`);
});

edit('core/src/lib.rs', (s) => {
  s.replace('pub mod nnlm;\n', 'pub mod nnlm;\nmod personal_picks;\n');
  s.replace('    history: RwLock<HashMap<String, HistoryEntry>>,\n', '    history: RwLock<HashMap<String, HistoryEntry>>,\n    personal_picks: RwLock<personal_picks::Picks>,\n');
  s.replace('            history: RwLock::new(HashMap::new()),\n', '            history: RwLock::new(HashMap::new()),\n            personal_picks: RwLock::new(personal_picks::Picks::new()),\n');
  s.replace('        // 这个候选是哪几个词拼的（整句「我发给你」= 我 | 发给 | 你）', `        if self.learning.enabled() && personal_picks::eligible(word) {
            let allowed = self.forgotten.read().is_ok_and(|words| words.get(word.as_str()).is_none_or(|cutoff| at_ms > *cutoff));
            if allowed && self.personal_picks.write().is_ok_and(|mut picks| personal_picks::add(&mut picks, word)) {
                changes.push(learn::Change::PersonalPick { word: word.clone(), at_ms, undo: false });
            }
        }
        // 这个候选是哪几个词拼的（整句「我发给你」= 我 | 发给 | 你）`);
  s.replace('            learn::Change::Pair {\n                prev,\n', `            learn::Change::PersonalPick { word, at_ms, undo } => {
                if undo || !self.forgotten.read().is_ok_and(|words| words.get(&word).is_none_or(|cutoff| at_ms > *cutoff)) {
                    return false;
                }
                return self.personal_picks.write().is_ok_and(|mut picks| personal_picks::subtract(&mut picks, &word));
            }
            learn::Change::Pair {
                prev,
`);
  s.replace('        *history = snapshot.words.into_iter().collect();\n', '        *history = snapshot.words.into_iter().collect();\n        *self.personal_picks.write().map_err(|_| anyhow::anyhow!("personal picks lock poisoned"))? = snapshot.personal_picks;\n');
  s.replace('    pub fn with_config(mut self, config: EngineConfig) -> Self {', `    fn personal_pick_count(&self, word: &str) -> u64 {
        self.personal_picks.read().ok().and_then(|picks| picks.get(word).copied()).unwrap_or(0)
    }

    fn promote_personal_frequency(&self, candidates: &mut [Candidate]) {
        let Ok(picks) = self.personal_picks.read() else { return; };
        let count = |c: &Candidate| exact_pick_count(&picks, c);
        if candidates.iter().any(|c| count(c) > 0) {
            candidates.sort_by_cached_key(|c| std::cmp::Reverse(count(c)));
            make_scores_monotonic(candidates);
        }
    }

    pub fn with_config(mut self, config: EngineConfig) -> Self {`);
  s.replace('        let mut forgot = self.lexicon.remove(word);\n', '        let mut forgot = self.lexicon.remove(word);\n        if let Ok(mut picks) = self.personal_picks.write() { forgot |= picks.remove(word).is_some(); }\n');
  s.replace('            || self.new_words.read().is_ok_and(|n| n.contains_key(word))', '            || self.personal_pick_count(word) > 0\n            || self.new_words.read().is_ok_and(|n| n.contains_key(word))');
  s.replace('            let mut merged = dedupe_by_text(merged);', '            let mut merged = dedupe_by_text(merged, &self.personal_picks);');
  s.replace('            merged.truncate(max);\n            // 第一名所在的读法', '            self.promote_personal_frequency(&mut merged);\n            self.promote_custom(&mut merged);\n            merged.truncate(max);\n            // 第一名所在的读法');
  s.replace('        pin_single_initial(&normalized, &mut result);\n        self.promote_custom', '        pin_single_initial(&normalized, &mut result);\n        self.promote_personal_frequency(&mut result);\n        self.promote_custom');
  s.replace('        let mut result = dedupe_by_text(merged);', '        let mut result = dedupe_by_text(merged, &self.personal_picks);');
  s.replace('        result.truncate(self.config.max_candidates.max(1));\n        Ok(result)\n    }\n\n    /// 输入正好是一个完整音节', '        self.promote_personal_frequency(&mut result);\n        result.truncate(self.config.max_candidates.max(1));\n        Ok(result)\n    }\n\n    /// 输入正好是一个完整音节');
  s.replace('                if !exact || personal.score > existing.score {', '                if !exact || personal.score > existing.score\n                    || (fuzzy && personal.pinyin != existing.pinyin && self.personal_pick_count(&personal.text) > 0)\n                {');
  s.replace('                if f64::from(candidate.features.history_use_count) < learn::MIN_PICK_HEAT\n                    && !self.lexicon.is_custom', '                if f64::from(candidate.features.history_use_count) < learn::MIN_PICK_HEAT\n                    && self.personal_pick_count(&candidate.text) == 0\n                    && !self.lexicon.is_custom');
  s.replace('        let mut deduped = dedupe_by_text(candidates);', '        let mut deduped = dedupe_by_text(candidates, &self.personal_picks);');
  s.replace('        promote_picked(&mut deduped);\n        self.promote_custom', '        promote_picked(&mut deduped);\n        self.promote_personal_frequency(&mut deduped);\n        self.promote_custom');
  s.replace('                || (self.history_heat(word, at_ms) < learn::MIN_PICK_HEAT\n', '                || (self.personal_pick_count(word) == 0 && self.history_heat(word, at_ms) < learn::MIN_PICK_HEAT\n');
  s.replace('    f64::from(c.features.history_use_count) >= learn::MIN_PICK_HEAT\n        && c.features.coverage_score >= 1.0', `    f64::from(c.features.history_use_count) >= learn::MIN_PICK_HEAT && exact_pick_candidate(c)
}

fn exact_pick_count(picks: &personal_picks::Picks, c: &Candidate) -> u64 {
    if exact_pick_candidate(c) { picks.get(&c.text).copied().unwrap_or(0) } else { 0 }
}

fn exact_pick_candidate(c: &Candidate) -> bool {
    c.features.coverage_score >= 1.0`);
  s.replace('fn dedupe_by_text(candidates: Vec<Candidate>) -> Vec<Candidate> {\n    let mut best:', 'fn dedupe_by_text(candidates: Vec<Candidate>, counts: &RwLock<personal_picks::Picks>) -> Vec<Candidate> {\n    let counts = counts.read().ok();\n    let count = |c: &Candidate| counts.as_ref().map_or(0, |picks| exact_pick_count(picks, c));\n    let mut best:');
  s.replace('\n            Entry::Occupied(mut slot) => {\n                if candidate.score > slot.get().score {', '\n            Entry::Occupied(mut slot) => {\n                let preference = count(&candidate).cmp(&count(slot.get()));\n                if preference.is_gt() || (preference.is_eq() && candidate.score > slot.get().score) {');
  s.replace('    #[test]\n    fn engine_start_learn_peer_refresh_does_not_readd_remote_counts() {', `    #[test]
    fn cumulative_picks_rank_first_after_ages_restart_and_peer_undo() {
        let directory = Directory::new();
        let make = || {
            let lexicon = MemoryLexicon::from_tsv_str(concat!(
                "ma\\t吗\\t1000000\\nma\\t骂\\t1\\n",
                "fu zhi\\t复制\\t1000000\\nfu zhi\\t赋值\\t1\\n",
                "xiang liang hua\\t想两话\\t1000000\\nxiang liang hua\\t向量化\\t1\\n",
            )).unwrap();
            Engine::new(Arc::new(lexicon), Arc::new(BigramLm::default())).with_config(EngineConfig {
                beam: BeamConfig { beam_size: 1, max_expansions_per_state: 1, ..BeamConfig::default() },
                max_candidates: 1, prefix_candidates: 0, more_candidates: false,
                english_candidate: false, ..EngineConfig::default()
            })
        };
        let samples = [("ma", "吗", "骂"), ("fuzhi", "复制", "赋值"), ("xianglianghua", "想两话", "向量化")];
        let now = now_ms();
        let old = now - 600 * 24 * 60 * 60 * 1000;
        {
            let a = make(); let b = make();
            a.start_learning_store(&directory.0).unwrap();
            b.start_learning_store(&directory.0).unwrap();
            for (input, generic, chosen) in samples {
                assert_eq!(a.input_at(input, now)[0].text, generic);
                a.record_selection_at(chosen, old);
                b.record_selection_at(chosen, old + 1);
                a.record_selection_at(chosen, old + 2);
                let mark = a.learn_mark();
                a.record_selection_at(chosen, now);
                assert!(a.undo_learning(mark, a.learn_mark()));
                b.record_selection_at(generic, now);
            }
            a.save_learning().unwrap(); b.save_learning().unwrap();
        }
        let restored = make(); restored.start_learning_store(&directory.0).unwrap(); restored.save_learning().unwrap();
        for (input, generic, chosen) in samples {
            assert_eq!(restored.personal_pick_count(chosen), 3);
            assert_eq!(restored.personal_pick_count(generic), 1);
            assert_eq!(restored.input_at(input, now)[0].text, chosen);
        }
        assert!(restored.forget_word("向量化")); restored.save_learning().unwrap();
        assert_eq!(restored.personal_pick_count("向量化"), 0);
        assert_eq!(restored.input_at("xianglianghua", now)[0].text, "想两话");
    }

    #[test]
    fn engine_start_learn_peer_refresh_does_not_readd_remote_counts() {`);
});

edit('core/src/learning_store.rs', (s) => {
  s.replace('use crate::HistoryEntry;', 'use crate::{personal_picks, HistoryEntry};');
  s.replace('const CANONICAL: &str = "learning.v1.json";', 'const CANONICAL: &str = "learning.v1.json";\nconst PRE_FREQUENCY_BACKUP: &str = "learning.before-frequency.json";');
  s.replace('    pub words: BTreeMap<String, HistoryEntry>,', '    pub words: BTreeMap<String, HistoryEntry>,\n    pub(crate) personal_picks: personal_picks::Picks,');
  s.replace('struct State { generation: u64, snapshot:', 'struct State { generation: u64, frequency_format: bool, snapshot:');
  s.replace('Self {generation:0,snapshot:Snapshot::default()', 'Self {generation:0,frequency_format:false,snapshot:Snapshot::default()');
  s.replace('            let through=state.apply(actor.slot,actor.epoch,&events)?;let changed=!events.is_empty()&&before!=(actor.epoch,through);', `            let backup=directory.join(PRE_FREQUENCY_BACKUP);
            let previous=if !state.frequency_format && events.iter().any(|event|matches!(&event.operation, Operation::Change(Change::PersonalPick{..}))) && !backup.try_exists()? {Some(state.encode()?)}else{None};
            let through=state.apply(actor.slot,actor.epoch,&events)?;let changed=!events.is_empty()&&before!=(actor.epoch,through);
            // Older writers reject format 2; keep the pre-migration state before publishing it.
            if changed && state.frequency_format {if let Some(previous)=previous{atomic_write(&backup,&previous)?;}}`);
  s.replace('            Change::Pair{prev,cur,before,after}=>{\n', `            Change::PersonalPick{word,at_ms,undo}=>{
                if !personal_picks::eligible(&word) || self.snapshot.forgotten.get(&word).is_some_and(|cutoff| at_ms<=*cutoff) {return None;}
                let picks=&mut self.snapshot.personal_picks;
                if undo {if !personal_picks::subtract(picks,&word){return None;}}
                else if !personal_picks::add(picks,&word){return None;}
                self.frequency_format=true;
                Change::PersonalPick{word,at_ms,undo}
            }
            Change::Pair{prev,cur,before,after}=>{
`);
  s.replace('        self.snapshot.forgotten.insert(key.clone(),cutoff);', '        self.snapshot.forgotten.insert(key.clone(),cutoff);\n        self.snapshot.personal_picks.remove(word);');
  s.replace('    fn prune(&mut self){\n', `    fn prune(&mut self){
        if self.snapshot.personal_picks.len()>personal_picks::MAX_PICKS{
            personal_picks::prune(&mut self.snapshot.personal_picks);
            let live=&self.snapshot.personal_picks;
            for receipt in &mut self.receipts {receipt.undo.retain(|entry| match &entry.change {
                Change::PersonalPick{word,..}=>live.contains_key(word), _=>true,
            });}
        }
`);
  s.replace('json!({"version":1,"generation":self.generation,', 'json!({"version":if self.frequency_format {2} else {1},"generation":self.generation,');
  s.replace('if uint(&value["version"])?!=1{bail!("不支持的学习文件版本");}', 'let version=uint(&value["version"])?;if !matches!(version,1|2){bail!("不支持的学习文件版本");}');
  s.replace('let mut state=Self{generation:uint(&value["generation"])?,snapshot:parse_snapshot(&value["snapshot"])?,..Self::default()}', 'let mut state=Self{generation:uint(&value["generation"])?,frequency_format:version==2,snapshot:parse_snapshot(&value["snapshot"],version==2)?,..Self::default()}');
  s.replace('fn reverse(change:Change)->Change{match change{\n', 'fn reverse(change:Change)->Change{match change{\n    Change::PersonalPick{word,at_ms,undo}=>Change::PersonalPick{word,at_ms,undo:!undo},\n');
  s.replace('fn change_value(change:&Change)->Value{match change{\n', 'fn change_value(change:&Change)->Value{match change{\n    Change::PersonalPick{word,at_ms,undo}=>json!(["pick",word,at_ms,undo]),\n');
  s.replace('    "p" if r.len()==5=>Change::Pair', '    "pick" if r.len()==4=>Change::PersonalPick{word:text(&r[1])?.into(),at_ms:uint(&r[2])?,undo:boolean(&r[3])?},\n    "p" if r.len()==5=>Change::Pair');
  s.replace('    "words":s.words.iter().map(|(w,e)|json!([w,heat_value(*e)])).collect::<Vec<_>>(),', '    "words":s.words.iter().map(|(w,e)|json!([w,heat_value(*e)])).collect::<Vec<_>>(),\n    "personal_picks":s.personal_picks.iter().map(|(w,n)|json!([w,n])).collect::<Vec<_>>(),');
  s.replace('fn parse_snapshot(v:&Value)->Result<Snapshot>{\n    let mut s=Snapshot::default();', `fn parse_snapshot(v:&Value, frequency_format:bool)->Result<Snapshot>{
    let mut s=Snapshot::default();
    if frequency_format {
        let rows=array(&v["personal_picks"])?;
        if rows.len()>personal_picks::MAX_PICKS{bail!("累计选词记录超过容量");}
        for value in rows {
            let fields=row(value,2)?;let word=text(&fields[0])?;let count=uint(&fields[1])?;
            if !personal_picks::eligible(word) || count==0 || s.personal_picks.insert(word.to_owned(),count).is_some(){bail!("累计选词记录不合法");}
        }
    }`);
});
