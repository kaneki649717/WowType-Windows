//! Real State/LearningStore regressions; included only by the v6 materializer.
use super::*;
use std::sync::atomic::{AtomicUsize, Ordering};

static NEXT: AtomicUsize = AtomicUsize::new(0);
struct Directory(std::path::PathBuf);
impl Directory {
    fn new() -> Self {
        let path=std::env::temp_dir().join(format!("wowtype-reading-store-v6-{}-{}",std::process::id(),NEXT.fetch_add(1,Ordering::Relaxed)));
        std::fs::create_dir_all(&path).unwrap();Self(path)
    }
}
impl Drop for Directory { fn drop(&mut self) { let _=std::fs::remove_dir_all(&self.0); } }
fn pick(sequence:u64,word:&str,pinyin:&str,at:u64)->Event{
    Event{sequence,operation:Operation::Change(Change::ReadingPick{word:word.into(),pinyin:pinyin.into(),at_ms:at,undo:false})}
}
fn word(sequence:u64,text:&str,count:f64,at:u64)->Event{
    Event{sequence,operation:Operation::Change(Change::Word{word:text.into(),before:None,after:Some(HistoryEntry{count,last_used_ms:at})})}
}
fn value(state:&State)->Value{serde_json::from_slice(&state.encode().unwrap()).unwrap()}
fn decode(v:&Value)->Result<State>{State::decode(&serde_json::to_vec(v).unwrap())}
fn v3()->Value{let mut state=State::default();state.frequency_format=true;state.reading_format=true;value(&state)}
fn reading_change(word:&str,pinyin:&str,at:u64)->Change{Change::ReadingPick{word:word.into(),pinyin:pinyin.into(),at_ms:at,undo:false}}
fn flush_after_repair(store:&LearningStore){
    let deadline=Instant::now()+Duration::from_secs(5);
    loop{match store.wait(){Ok(())=>break,Err(error)=>{assert!(Instant::now()<deadline,"repair did not recover: {error:#}");std::thread::sleep(Duration::from_millis(10));}}}
}
fn seed_v2(directory:&Path)->Vec<u8>{
    let mut state=State::default();state.frequency_format=true;state.snapshot.personal_picks.insert("行".into(),7);
    let mut bytes=b" \n".to_vec();bytes.extend(state.encode().unwrap());bytes.push(b'\n');
    std::fs::write(directory.join(CANONICAL),&bytes).unwrap();bytes
}

#[test]
fn reading_keys_are_full_segmented_and_preserve_erhua(){
    assert_eq!(personal_readings::canonical("hua'r").as_deref(),Some("hua r"));
    assert_eq!(personal_readings::canonical("huar").as_deref(),Some("hua r"));
    assert_ne!(personal_readings::canonical("hua r"),personal_readings::canonical("hua er"));
    assert_ne!(personal_readings::canonical("xi an"),personal_readings::canonical("xian"));
    for invalid in ["", "n", "sh", "nihao", "r", "hua r r", "not-pinyin"]{assert!(personal_readings::canonical(invalid).is_none(),"{invalid}");}
    let mut rows=personal_readings::Readings::new();
    assert!(personal_readings::add(&mut rows,"花儿","huar"));
    assert_eq!(personal_readings::count(&rows,"花儿","hua r"),1);
    assert_eq!(personal_readings::count(&rows,"花儿","hua er"),0);
    assert!(personal_readings::subtract(&mut rows,"花儿","hua'r"));assert!(rows.is_empty());
    assert!(!personal_readings::add(&mut rows,"rawTerminalPassword","ni"));assert!(rows.is_empty());
}

#[test]
fn reading_add_is_checked_atomic_and_totals_saturate(){
    let mut state=State::default();state.frequency_format=true;state.reading_format=true;
    state.snapshot.reading_picks.insert("行".into(),BTreeMap::from([("xing".into(),u64::MAX),("hang".into(),1)]));
    let before=state.snapshot.reading_picks.clone();
    state.apply(0,1,&[pick(1,"行","xing",1)]).unwrap();
    assert_eq!(state.snapshot.reading_picks,before);assert!(state.receipts[0].undo.is_empty());
    assert_eq!(personal_readings::total(&before,"行"),u64::MAX);
    assert_eq!(State::decode(&state.encode().unwrap()).unwrap().snapshot.reading_picks,before);
}

#[test]
fn strict_readings_reject_bad_counts_keys_and_duplicates(){
    let mut good=v3();good["snapshot"]["reading_picks"]=json!([["行","xing",1]]);assert!(decode(&good).is_ok());
    for rows in [json!([["行","xing",0]]),json!([["行","xing",-1]]),json!([["行","xing",1.5]]),json!([["行","xing",true]]),json!([["行","xing","1"]]),json!([["行","xing",1],["行","xing",2]]),json!([["行","n",1]]),json!([["花儿","huar",1]]),json!([["行"," xing",1]]),json!([["行","xing",1,2]]),json!([["ascii","xing",1]])]{
        let mut bad=v3();bad["snapshot"]["reading_picks"]=rows;assert!(decode(&bad).is_err(),"{bad}");
    }
    let mut missing=v3();missing["snapshot"].as_object_mut().unwrap().remove("reading_picks");assert!(decode(&missing).is_err());
    let mut legacy=good.clone();legacy["version"]=json!(2);assert!(decode(&legacy).is_err());
    let mut overflow=serde_json::to_string(&good).unwrap();overflow=overflow.replace("\"xing\",1]","\"xing\",18446744073709551616]");assert!(State::decode(overflow.as_bytes()).is_err());
}

#[test]
fn strict_reading_receipts_reject_bad_metadata(){
    let mut state=State::default();state.apply(0,1,&[pick(1,"行","xing",1)]).unwrap();let good=value(&state);assert!(decode(&good).is_ok());
    for change in [json!(["reading_pick","行","n",1,false]),json!(["reading_pick","行","xing",-1,false]),json!(["reading_pick","行","xing",1,1]),json!(["reading_pick","花儿","huar",1,false])]{
        let mut bad=good.clone();bad["receipts"][0]["undo"][0][1]=change;assert!(decode(&bad).is_err());
    }
    let mut bad=good.clone();bad["receipts"][0]["undo"][0][2]=json!(true);assert!(decode(&bad).is_err());
    let mut bad=good.clone();bad["receipts"][0]["undo"][0][3]=json!([0,1,1]);assert!(decode(&bad).is_err());
    let mut bad=good.clone();bad["receipts"][0]["undo"][0][0]=json!(0);assert!(decode(&bad).is_err());
    let mut bad=good.clone();bad["version"]=json!(2);bad["snapshot"].as_object_mut().unwrap().remove("reading_picks");assert!(decode(&bad).is_err());
}

#[test]
fn strict_readings_reject_both_capacity_overruns(){
    let mut per_word=v3();per_word["snapshot"]["reading_picks"]=json!(crate::syllable::SYLLABLES.iter().take(personal_readings::MAX_WORD_READINGS+1).map(|p|json!(["行",p,1])).collect::<Vec<_>>());assert!(decode(&per_word).is_err());
    let mut global=v3();global["snapshot"]["reading_picks"]=json!((0..=personal_readings::MAX_READINGS).map(|i|json!([format!("{}{}",char::from_u32(0x4e00+(i/20_000)as u32).unwrap(),char::from_u32(0x4e00+(i%20_000)as u32).unwrap()),"a",1])).collect::<Vec<_>>());assert!(decode(&global).is_err());
}

#[test]
fn cap_prune_drops_stale_reading_undo_without_manufacturing_legacy(){
    let mut state=State::default();state.apply(0,1,&[pick(1,"行","a",1)]).unwrap();
    for p in crate::syllable::SYLLABLES.iter().skip(1).take(personal_readings::MAX_WORD_READINGS){state.snapshot.reading_picks.get_mut("行").unwrap().insert((*p).into(),2);}
    state.prune();assert_eq!(personal_readings::count(&state.snapshot.reading_picks,"行","a"),0);
    assert!(state.receipts[0].undo.is_empty());assert!(state.snapshot.personal_picks.is_empty());
    state.apply(0,1,&[pick(2,"行","a",2),Event{sequence:3,operation:Operation::Undo(1)}]).unwrap();
    assert_eq!(personal_readings::count(&state.snapshot.reading_picks,"行","a"),1);
    let mut rows=personal_readings::Readings::new();
    for i in 0..=personal_readings::MAX_READINGS{let text=format!("{}{}",char::from_u32(0x4e00+(i/20_000)as u32).unwrap(),char::from_u32(0x4e00+(i%20_000)as u32).unwrap());rows.insert(text,BTreeMap::from([("a".into(),if i==0{1}else{2})]));}
    assert_eq!(personal_readings::prune(&mut rows).len(),1);assert_eq!(rows.values().map(BTreeMap::len).sum::<usize>(),personal_readings::MAX_READINGS);
}

#[test]
fn legacy_undo_and_reading_undo_remain_separate_authorities(){
    let mut state=State::default();let at=crate::now_ms();
    state.apply(0,1,&[Event{sequence:1,operation:Operation::Change(Change::PersonalPick{word:"行".into(),at_ms:at,undo:false})},pick(2,"行","xing",at)]).unwrap();
    state.apply(1,1,&[pick(1,"行","xing",at),pick(2,"行","hang",at)]).unwrap();
    state.apply(0,1,&[Event{sequence:3,operation:Operation::Undo(1)}]).unwrap();
    assert!(state.snapshot.personal_picks.is_empty());assert_eq!(personal_readings::total(&state.snapshot.reading_picks,"行"),3);
    state.apply(0,1,&[Event{sequence:4,operation:Operation::Undo(2)},Event{sequence:5,operation:Operation::Undo(2)}]).unwrap();
    assert_eq!(personal_readings::count(&state.snapshot.reading_picks,"行","xing"),1);assert_eq!(personal_readings::count(&state.snapshot.reading_picks,"行","hang"),1);
    let bytes=state.encode().unwrap();let mut state=State::decode(&bytes).unwrap();state.apply(1,1,&[pick(1,"行","xing",at),pick(2,"行","hang",at)]).unwrap();assert_eq!(personal_readings::total(&state.snapshot.reading_picks,"行"),2);
}

#[test]
fn metadata_undo_uses_matching_peer_readings_and_preserves_manual_rows(){
    let mut state=State::default();let at=crate::now_ms();
    state.apply(0,1,&[
        pick(1,"行","xing",at),Event{sequence:2,operation:Operation::Pinyin("行".into(),"xing".into(),1.0,false,at)},
        pick(3,"行","hang",at),Event{sequence:4,operation:Operation::Pinyin("行".into(),"hang".into(),1.0,false,at)},
    ]).unwrap();
    assert_eq!(state.snapshot.user["行"].pinyin,"hang");assert_eq!(state.snapshot.user["行"].frequency,1000.0);
    state.apply(1,1,&[pick(1,"行","xing",at)]).unwrap();
    state.apply(0,1,&[Event{sequence:5,operation:Operation::Undo(4)}]).unwrap();
    assert_eq!(state.snapshot.user["行"].pinyin,"xing");assert!(state.snapshot.user["行"].automatic);assert_eq!(state.snapshot.user["行"].frequency,2000.0);
    state.apply(0,1,&[Event{sequence:6,operation:Operation::Undo(1)}]).unwrap();assert_eq!(state.snapshot.user["行"].frequency,1000.0);
    state.apply(1,1,&[Event{sequence:2,operation:Operation::Undo(1)}]).unwrap();
    assert_eq!(personal_readings::count(&state.snapshot.reading_picks,"行","xing"),0);assert_eq!(personal_readings::count(&state.snapshot.reading_picks,"行","hang"),1);assert_eq!(state.snapshot.user["行"].frequency,0.0);
    let mut state=State::decode(&state.encode().unwrap()).unwrap();assert_eq!(state.snapshot.user["行"].frequency,0.0);
    state.apply(2,1,&[Event{sequence:1,operation:Operation::PutUser("行".into(),"xing".into(),7777.0)}]).unwrap();
    state.apply(0,1,&[Event{sequence:7,operation:Operation::Undo(2)}]).unwrap();
    state.apply(2,1,&[pick(2,"行","xing",at),Event{sequence:3,operation:Operation::Undo(2)}]).unwrap();
    assert_eq!(state.snapshot.user["行"].pinyin,"xing");assert!(!state.snapshot.user["行"].automatic);assert_eq!(state.snapshot.user["行"].frequency,7777.0);assert!(state.snapshot.manual_words.contains("行"));
}

#[test]
fn metadata_undo_restores_import_false_without_minting_manual_evidence(){
    let mut state=State::default();state.frequency_format=true;
    state.snapshot.user.insert("行".into(),UserWord{pinyin:"xing".into(),frequency:9000.0,automatic:false});
    state.apply(0,1,&[pick(1,"行","hang",1),Event{sequence:2,operation:Operation::Pinyin("行".into(),"hang".into(),1.0,false,1)}]).unwrap();
    state.apply(1,1,&[pick(1,"行","xing",1)]).unwrap();
    state.apply(0,1,&[Event{sequence:3,operation:Operation::Undo(2)}]).unwrap();
    assert_eq!(state.snapshot.user["行"].pinyin,"xing");assert!(!state.snapshot.user["行"].automatic);assert_eq!(state.snapshot.user["行"].frequency,9000.0);assert!(state.snapshot.manual_words.is_empty());
    assert_eq!(personal_readings::count(&state.snapshot.reading_picks,"行","xing"),1);assert_eq!(personal_readings::count(&state.snapshot.reading_picks,"行","hang"),1);
}

#[test]
fn forget_blocks_late_deltas_and_clears_stale_reading_undo(){
    let mut state=State::default();state.apply(0,1,&[pick(1,"行","xing",10)]).unwrap();
    state.apply(1,1,&[Event{sequence:1,operation:Operation::Forget("行".into(),20)}]).unwrap();
    state.apply(0,1,&[pick(2,"行","xing",10),pick(3,"行","xing",21),Event{sequence:4,operation:Operation::Undo(1)}]).unwrap();
    assert_eq!(personal_readings::count(&state.snapshot.reading_picks,"行","xing"),1);
    // Existing cumulative semantics: without per-pick timestamps, a late forget
    // also clears a newer aggregate. Do not claim timestamp-perfect subtraction.
    state.apply(1,1,&[Event{sequence:2,operation:Operation::Forget("行".into(),20)}]).unwrap();assert!(state.snapshot.reading_picks.is_empty());
}

#[test]
fn manual_words_require_real_current_stamps_not_import_flags(){
    let directory=Directory::new();std::fs::write(directory.0.join("user.tsv"),"ni\t呢\t8000\n").unwrap();let mut state=read_state(&directory.0).unwrap();
    state.apply(0,1,&[]).unwrap();assert!(state.snapshot.manual_words.is_empty());assert!(!state.snapshot.user["呢"].automatic);
    state.apply(0,1,&[Event{sequence:1,operation:Operation::PutUser("呢".into(),"ne".into(),9000.0)}]).unwrap();assert!(state.snapshot.manual_words.contains("呢"));
    let bytes=state.encode().unwrap();assert!(!String::from_utf8(bytes.clone()).unwrap().contains("manual_words"));let mut restored=State::decode(&bytes).unwrap();restored.apply(0,2,&[]).unwrap();assert!(restored.snapshot.manual_words.contains("呢"));
    let mut bad=value(&state);bad["versions"][0][3]=json!(2);assert!(decode(&bad).is_err());
    let mut bad=value(&state);let row=bad["versions"][0].clone();bad["versions"].as_array_mut().unwrap().push(row);assert!(decode(&bad).is_err());
    restored.apply(0,2,&[Event{sequence:1,operation:Operation::RemoveUser("呢".into())}]).unwrap();assert!(restored.snapshot.manual_words.is_empty());
}

#[test]
fn text_heat_and_imported_alias_do_not_confirm_an_unpicked_reading(){
    let mut state=State::default();state.frequency_format=true;state.snapshot.user.insert("呢".into(),UserWord{pinyin:"ni".into(),frequency:8000.0,automatic:false});
    let at=crate::now_ms();state.apply(0,1,&[word(1,"呢",100.0,at),pick(2,"呢","ne",at),Event{sequence:3,operation:Operation::Pinyin("呢".into(),"ni".into(),3.0,true,at)}]).unwrap();
    assert_eq!(personal_readings::count(&state.snapshot.reading_picks,"呢","ni"),0);assert_eq!(personal_readings::count(&state.snapshot.reading_picks,"呢","ne"),1);assert!(!state.versions.contains_key("u\0呢"));assert!(state.snapshot.manual_words.is_empty());
    state.apply(0,1,&[pick(4,"呢","ne",at),pick(5,"呢","ne",at),Event{sequence:6,operation:Operation::Pinyin("呢".into(),"ne".into(),3.0,false,at)}]).unwrap();assert_eq!(state.snapshot.user["呢"].pinyin,"ne");assert_eq!(state.snapshot.user["呢"].frequency,3000.0);
    state.apply(0,1,&[word(7,"呢",100.0,at)]).unwrap();assert_eq!(state.snapshot.user["呢"].frequency,3000.0);
    state.apply(0,1,&[Event{sequence:8,operation:Operation::PutUser("呢".into(),"ni".into(),9999.0)},pick(9,"呢","ne",at),Event{sequence:10,operation:Operation::Pinyin("呢".into(),"ne".into(),1.0,false,at)}]).unwrap();assert_eq!(state.snapshot.user["呢"].pinyin,"ni");assert_eq!(state.snapshot.user["呢"].frequency,9999.0);assert!(state.snapshot.manual_words.contains("呢"));
}

#[test]
fn real_stores_merge_reading_deltas_peer_undo_and_restart_exactly_once(){
    let directory=Directory::new();let at=crate::now_ms();let a=LearningStore::default();let b=LearningStore::default();a.start(&directory.0).unwrap();b.start(&directory.0).unwrap();
    a.change(1,reading_change("行","xing",at),3.0);b.change(1,reading_change("行","hang",at),3.0);a.wait().unwrap();b.wait().unwrap();a.wait().unwrap();b.wait().unwrap();
    let state=read_state(&directory.0).unwrap();assert_eq!(personal_readings::total(&state.snapshot.reading_picks,"行"),2);assert!(state.snapshot.personal_picks.is_empty());assert_eq!(value(&state)["version"],json!(3));
    assert!(a.undo(1));a.wait().unwrap();let state=read_state(&directory.0).unwrap();assert_eq!(personal_readings::count(&state.snapshot.reading_picks,"行","xing"),0);assert_eq!(personal_readings::count(&state.snapshot.reading_picks,"行","hang"),1);
    assert!(a.undo(1));a.wait().unwrap();drop(a);drop(b);
    let c=LearningStore::default();c.start(&directory.0).unwrap();c.change(1,reading_change("行","hang",at),3.0);c.wait().unwrap();assert_eq!(personal_readings::count(&read_state(&directory.0).unwrap().snapshot.reading_picks,"行","hang"),2);
}

#[test]
fn real_v2_migration_preserves_exact_canonical_bytes_and_legacy_counts(){
    let directory=Directory::new();let before=seed_v2(&directory.0);let store=LearningStore::default();store.start(&directory.0).unwrap();store.change(1,reading_change("行","xing",1),3.0);store.wait().unwrap();
    assert_eq!(std::fs::read(directory.0.join(PRE_READING_BACKUP)).unwrap(),before);assert_eq!(std::fs::read(directory.0.join(PRE_READING_LATEST_BACKUP)).unwrap(),before);
    let state=read_state(&directory.0).unwrap();assert_eq!(state.snapshot.personal_picks["行"],7);assert_eq!(personal_readings::count(&state.snapshot.reading_picks,"行","xing"),1);assert_eq!(value(&state)["version"],json!(3));
    let previous:Value=serde_json::from_slice(&before).unwrap();assert_eq!(previous["version"],json!(2));assert_eq!(previous["snapshot"]["personal_picks"],json!([["行",7]]));
    assert!(store.undo(1));store.wait().unwrap();let state=read_state(&directory.0).unwrap();assert!(state.snapshot.reading_picks.is_empty());assert_eq!(state.snapshot.personal_picks["行"],7);
    assert_eq!(std::fs::read(directory.0.join(PRE_READING_BACKUP)).unwrap(),before);assert_eq!(std::fs::read(directory.0.join(PRE_READING_LATEST_BACKUP)).unwrap(),before);
}

#[test]
fn real_backup_write_failure_keeps_canonical_pending_then_retries_once(){
    let directory=Directory::new();let before=seed_v2(&directory.0);let temporary=directory.0.join(format!(".{PRE_READING_BACKUP}.learning.tmp"));std::fs::create_dir(&temporary).unwrap();
    let store=LearningStore::default();store.start(&directory.0).unwrap();store.change(1,reading_change("行","xing",1),3.0);assert!(store.wait().is_err());assert_eq!(std::fs::read(directory.0.join(CANONICAL)).unwrap(),before);assert!(!store.shared.lock().events.is_empty());
    std::fs::remove_dir(temporary).unwrap();flush_after_repair(&store);store.wait().unwrap();assert_eq!(personal_readings::count(&read_state(&directory.0).unwrap().snapshot.reading_picks,"行","xing"),1);assert_eq!(std::fs::read(directory.0.join(PRE_READING_BACKUP)).unwrap(),before);
}

#[test]
fn real_existing_directory_or_corrupt_backup_fails_closed(){
    for directory_backup in [true,false]{
        let directory=Directory::new();let before=seed_v2(&directory.0);let backup=directory.0.join(PRE_READING_BACKUP);
        if directory_backup{std::fs::create_dir(&backup).unwrap();}else{std::fs::write(&backup,b"{broken").unwrap();}
        let store=LearningStore::default();store.start(&directory.0).unwrap();store.change(1,reading_change("行","xing",1),3.0);assert!(store.wait().is_err());assert_eq!(std::fs::read(directory.0.join(CANONICAL)).unwrap(),before);assert!(!store.shared.lock().events.is_empty());
        if directory_backup{assert!(backup.is_dir());std::fs::remove_dir(&backup).unwrap();}else{assert_eq!(std::fs::read(&backup).unwrap(),b"{broken");std::fs::remove_file(&backup).unwrap();}
        flush_after_repair(&store);assert_eq!(personal_readings::count(&read_state(&directory.0).unwrap().snapshot.reading_picks,"行","xing"),1);
    }
}

#[test]
fn real_existing_valid_backup_is_never_overwritten(){
    let directory=Directory::new();let before=seed_v2(&directory.0);let earlier=State::default().encode().unwrap();std::fs::write(directory.0.join(PRE_READING_BACKUP),&earlier).unwrap();
    let store=LearningStore::default();store.start(&directory.0).unwrap();store.change(1,reading_change("行","xing",1),3.0);store.wait().unwrap();
    assert_eq!(std::fs::read(directory.0.join(PRE_READING_BACKUP)).unwrap(),earlier);assert_eq!(std::fs::read(directory.0.join(PRE_READING_LATEST_BACKUP)).unwrap(),before);
}

#[test]
fn real_canonical_failure_after_backup_keeps_receipt_retry_idempotent(){
    let directory=Directory::new();let before=seed_v2(&directory.0);let temporary=directory.0.join(format!(".{CANONICAL}.learning.tmp"));std::fs::create_dir(&temporary).unwrap();
    let store=LearningStore::default();store.start(&directory.0).unwrap();store.change(1,reading_change("行","xing",1),3.0);assert!(store.wait().is_err());assert_eq!(std::fs::read(directory.0.join(CANONICAL)).unwrap(),before);assert_eq!(std::fs::read(directory.0.join(PRE_READING_BACKUP)).unwrap(),before);
    std::fs::remove_dir(temporary).unwrap();flush_after_repair(&store);assert_eq!(personal_readings::count(&read_state(&directory.0).unwrap().snapshot.reading_picks,"行","xing"),1);assert_eq!(std::fs::read(directory.0.join(PRE_READING_BACKUP)).unwrap(),before);
}

#[test]
fn real_failed_publish_then_leased_v2_commit_refreshes_latest_preimage(){
    let directory=Directory::new();let first=seed_v2(&directory.0);
    // Reserve a distinct real lease before the v3 store starts. This actor uses
    // only v2 PersonalPick events; the saved-old-binary IPC test lives elsewhere.
    let old=acquire_actor(&directory.0).unwrap();
    let temporary=directory.0.join(format!(".{CANONICAL}.learning.tmp"));std::fs::create_dir(&temporary).unwrap();
    let store=LearningStore::default();store.start(&directory.0).unwrap();store.change(1,reading_change("行","xing",1),3.0);
    assert!(store.wait().is_err());assert!(!store.shared.lock().events.is_empty());
    assert_eq!(std::fs::read(directory.0.join(CANONICAL)).unwrap(),first);
    assert_eq!(std::fs::read(directory.0.join(PRE_READING_BACKUP)).unwrap(),first);assert_eq!(std::fs::read(directory.0.join(PRE_READING_LATEST_BACKUP)).unwrap(),first);
    let latest={
        // Serialize the v2 B commit ahead of any background v3 retry, not a
        // timing sleep. Both actors continue to use the same product lock.
        let _lock=FileLock::open(&directory.0.join("learning.lock"),false).unwrap();
        let mut state=read_state(&directory.0).unwrap();assert!(!state.reading_format);assert_eq!(value(&state)["version"],json!(2));
        state.apply(old.slot,old.epoch,&[Event{sequence:1,operation:Operation::Change(Change::PersonalPick{word:"行".into(),at_ms:2,undo:false})}]).unwrap();
        state.generation=state.generation.checked_add(1).unwrap();
        let mut bytes=b"\n ".to_vec();bytes.extend(state.encode().unwrap());bytes.push(b'\n');
        std::fs::remove_dir(&temporary).unwrap();atomic_write(&directory.0.join(CANONICAL),&bytes).unwrap();
        assert_eq!(read_state(&directory.0).unwrap().snapshot.personal_picks["行"],8);
        assert_eq!(std::fs::read(directory.0.join(PRE_READING_LATEST_BACKUP)).unwrap(),first);bytes
    };
    assert_ne!(first,latest);flush_after_repair(&store);store.wait().unwrap();
    assert_eq!(std::fs::read(directory.0.join(PRE_READING_BACKUP)).unwrap(),first);assert_eq!(std::fs::read(directory.0.join(PRE_READING_LATEST_BACKUP)).unwrap(),latest);
    let state=read_state(&directory.0).unwrap();assert_eq!(value(&state)["version"],json!(3));assert_eq!(state.snapshot.personal_picks["行"],8);assert_eq!(personal_readings::count(&state.snapshot.reading_picks,"行","xing"),1);
    assert_eq!(state.receipts[old.slot].through,1);assert!(store.shared.lock().events.is_empty());
    assert!(store.undo(1));store.wait().unwrap();let state=read_state(&directory.0).unwrap();assert_eq!(state.snapshot.personal_picks["行"],8);assert!(state.snapshot.reading_picks.is_empty());
    assert_eq!(std::fs::read(directory.0.join(PRE_READING_BACKUP)).unwrap(),first);assert_eq!(std::fs::read(directory.0.join(PRE_READING_LATEST_BACKUP)).unwrap(),latest);
    let backups=std::fs::read_dir(&directory.0).unwrap().filter_map(|entry|entry.ok()).filter(|entry|entry.file_name().to_string_lossy().starts_with("learning.before-reading-frequency")).count();assert_eq!(backups,2);
}

#[test]
fn real_latest_write_failure_preserves_previous_backup_and_pending_delta(){
    let directory=Directory::new();let before=seed_v2(&directory.0);let older=State::default().encode().unwrap();
    std::fs::write(directory.0.join(PRE_READING_BACKUP),&before).unwrap();std::fs::write(directory.0.join(PRE_READING_LATEST_BACKUP),&older).unwrap();
    let temporary=directory.0.join(format!(".{PRE_READING_LATEST_BACKUP}.learning.tmp"));std::fs::create_dir(&temporary).unwrap();
    let store=LearningStore::default();store.start(&directory.0).unwrap();store.change(1,reading_change("行","xing",1),3.0);
    assert!(store.wait().is_err());assert!(!store.shared.lock().events.is_empty());assert_eq!(std::fs::read(directory.0.join(CANONICAL)).unwrap(),before);
    assert_eq!(std::fs::read(directory.0.join(PRE_READING_BACKUP)).unwrap(),before);assert_eq!(std::fs::read(directory.0.join(PRE_READING_LATEST_BACKUP)).unwrap(),older);
    std::fs::remove_dir(temporary).unwrap();flush_after_repair(&store);store.wait().unwrap();assert_eq!(personal_readings::count(&read_state(&directory.0).unwrap().snapshot.reading_picks,"行","xing"),1);
    assert_eq!(std::fs::read(directory.0.join(PRE_READING_BACKUP)).unwrap(),before);assert_eq!(std::fs::read(directory.0.join(PRE_READING_LATEST_BACKUP)).unwrap(),before);
}

#[test]
fn real_matching_latest_still_requires_successful_atomic_write(){
    let directory=Directory::new();let before=seed_v2(&directory.0);std::fs::write(directory.0.join(PRE_READING_BACKUP),&before).unwrap();std::fs::write(directory.0.join(PRE_READING_LATEST_BACKUP),&before).unwrap();
    let temporary=directory.0.join(format!(".{PRE_READING_LATEST_BACKUP}.learning.tmp"));std::fs::create_dir(&temporary).unwrap();
    let store=LearningStore::default();store.start(&directory.0).unwrap();store.change(1,reading_change("行","xing",1),3.0);assert!(store.wait().is_err());assert_eq!(std::fs::read(directory.0.join(CANONICAL)).unwrap(),before);assert!(!store.shared.lock().events.is_empty());
    std::fs::remove_dir(temporary).unwrap();flush_after_repair(&store);assert_eq!(personal_readings::count(&read_state(&directory.0).unwrap().snapshot.reading_picks,"行","xing"),1);
}

#[test]
fn real_latest_directory_corruption_oversize_or_v3_fails_closed_before_writes(){
    for kind in 0..4{
        let directory=Directory::new();let before=seed_v2(&directory.0);let latest=directory.0.join(PRE_READING_LATEST_BACKUP);
        let invalid_v3=serde_json::to_vec(&v3()).unwrap();
        match kind{0=>std::fs::create_dir(&latest).unwrap(),1=>std::fs::write(&latest,b"{broken").unwrap(),2=>File::create(&latest).unwrap().set_len((MAX_BYTES+1)as u64).unwrap(),_=>std::fs::write(&latest,&invalid_v3).unwrap()}
        let store=LearningStore::default();store.start(&directory.0).unwrap();store.change(1,reading_change("行","xing",1),3.0);assert!(store.wait().is_err());
        assert_eq!(std::fs::read(directory.0.join(CANONICAL)).unwrap(),before);assert!(!store.shared.lock().events.is_empty());assert!(!directory.0.join(PRE_READING_BACKUP).exists());
        match kind{0=>{assert!(latest.is_dir());std::fs::remove_dir(&latest).unwrap();},1=>{assert_eq!(std::fs::read(&latest).unwrap(),b"{broken");std::fs::remove_file(&latest).unwrap();},2=>{assert_eq!(std::fs::metadata(&latest).unwrap().len(),(MAX_BYTES+1)as u64);std::fs::remove_file(&latest).unwrap();},_=>{assert_eq!(std::fs::read(&latest).unwrap(),invalid_v3);std::fs::remove_file(&latest).unwrap();}}
        flush_after_repair(&store);store.wait().unwrap();assert_eq!(personal_readings::count(&read_state(&directory.0).unwrap().snapshot.reading_picks,"行","xing"),1);
        assert_eq!(std::fs::read(directory.0.join(PRE_READING_BACKUP)).unwrap(),before);assert_eq!(std::fs::read(&latest).unwrap(),before);
    }
}

#[test]
fn pre_reading_backup_rejects_invalid_source_before_creating_files(){
    let directory=Directory::new();
    for bytes in [b"{broken".to_vec(),serde_json::to_vec(&v3()).unwrap()]{
        assert!(preserve_pre_reading_backup(&directory.0,&bytes).is_err());assert!(!directory.0.join(PRE_READING_BACKUP).exists());assert!(!directory.0.join(PRE_READING_LATEST_BACKUP).exists());
    }
}

#[test]
fn malformed_canonical_never_uses_valid_backup_or_legacy(){
    let directory=Directory::new();let backup=State::default().encode().unwrap();
    std::fs::write(directory.0.join(PRE_READING_BACKUP),&backup).unwrap();std::fs::write(directory.0.join(PRE_READING_LATEST_BACKUP),&backup).unwrap();
    std::fs::write(directory.0.join("user.tsv"),"ni\t呢\t8000\n").unwrap();std::fs::write(directory.0.join(CANONICAL),b"{broken").unwrap();
    assert!(read_state(&directory.0).is_err());let store=LearningStore::default();store.start(&directory.0).unwrap();store.change(1,reading_change("行","xing",1),3.0);assert!(store.wait().is_err());assert_eq!(std::fs::read(directory.0.join(CANONICAL)).unwrap(),b"{broken");assert!(!store.shared.lock().events.is_empty());
    assert_eq!(std::fs::read(directory.0.join(PRE_READING_BACKUP)).unwrap(),backup);assert_eq!(std::fs::read(directory.0.join(PRE_READING_LATEST_BACKUP)).unwrap(),backup);
}
