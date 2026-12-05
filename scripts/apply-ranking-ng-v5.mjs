// Run only after the complete startup/privacy/cold-host/install materialization.
import { edit } from './preview-edit.mjs';
const mode = process.argv[2] ?? '--combined';
if (!['--tests-only', '--fixes-only', '--combined'].includes(mode)) throw new Error('Expected --tests-only, --fixes-only, or --combined');
if (mode !== '--fixes-only') {
  edit('core/src/lib.rs', s => {
    s.replace('pub mod autospace;\n', '#[cfg(test)]\n#[path = "ranking_ng_v5_tests.rs"]\nmod ranking_ng_v5_tests;\n#[cfg(test)]\n#[path = "ranking_ng_v5_fuzzy_tests.rs"]\nmod ranking_ng_v5_fuzzy_tests;\n\npub mod autospace;\n');
  });
}
if (mode !== '--tests-only') {
  edit('core/src/lib.rs', s => {
    // Heat remains exact-only. Real cumulative picks accept genuine compatible
    // full-coverage prefix/abbreviation paths without falsifying their features.
    s.replace('if exact_pick_candidate(c) { picks.get(&c.text).copied().unwrap_or(0) } else { 0 }', 'if compatible_pick_candidate(c) { picks.get(&c.text).copied().unwrap_or(0) } else { 0 }');
    s.replace('fn exact_pick_candidate(c: &Candidate) -> bool {', `fn compatible_pick_candidate(c: &Candidate) -> bool {
    c.features.coverage_score >= 1.0
        && c.features.typo_count == 0.0
        && !c.features.fuzzy
        && !c.words.is_empty()
        && c.words.iter().all(|w| w.known)
}

fn consonant_syllable_ambiguity(input: &str) -> bool {
    matches!(input, "ng" | "hm" | "hng")
}

fn consonant_words_first(input: &str, candidates: &mut [Candidate]) {
    if !consonant_syllable_ambiguity(input) { return; }
    // Stable within each bucket; cumulative picks are promoted afterwards.
    candidates.sort_by_key(|c| !(compatible_pick_candidate(c)
        && c.words.len() == 1 && c.text.chars().count() > 1));
    make_scores_monotonic(candidates);
}

fn exact_pick_candidate(c: &Candidate) -> bool {`);
    s.replace('            if !self.config.jianpin_fallback || any_known {', '            if !self.config.jianpin_fallback || (any_known && (self.config.shuangpin || !consonant_syllable_ambiguity(normalized))) {');
    s.replace('        self.promote_personal_frequency(&mut result);\n        result.truncate(self.config.max_candidates.max(1));\n        Ok(result)\n    }\n\n    /// 输入正好是一个完整音节', '        if !self.config.shuangpin { consonant_words_first(normalized, &mut result); }\n        self.promote_personal_frequency(&mut result);\n        result.truncate(self.config.max_candidates.max(1));\n        Ok(result)\n    }\n\n    /// 输入正好是一个完整音节');
    s.replace('        if self.config.more_candidates {\n            self.append_more_candidates(raw, display, &normalized, completion, &mut result)?;\n        }\n        Ok(result)', `        if self.config.more_candidates {
            self.append_more_candidates(raw, display, &normalized, completion, &mut result)?;
        }
        if !self.config.shuangpin { consonant_words_first(&normalized, &mut result); }
        self.promote_personal_frequency(&mut result);
        Ok(result)`);
    s.replace('        for personal in self.personal_exact_paths(graph, &lm, at_ms) {', '        for personal in self.personal_exact_paths(graph, &lm, at_ms).into_iter().chain(self.personal_compatible_paths(graph, &lm)) {');
    s.replace('    fn personal_exact_paths(\n', `    /// Long-tail BeamWord.pinyin describes the actual graph query. Ask the
    /// non-fuzzy lexicon whether that same reading really contains the word;
    /// preserve full/abbreviated/erhua syllables using the existing parser APIs.
    fn tail_word_is_fuzzy(&self, word: &BeamWord) -> bool {
        if !self.config.fuzzy { return false; }
        let query: Option<Vec<SyllableQuery>> = word.pinyin.split_whitespace().map(|part| {
            let bytes = part.as_bytes();
            if crate::syllable::is_abbrev_syllable(part) {
                let letter = if bytes.len() == 2 { crate::syllable::jianpin_digraph(bytes[0], bytes[1])? } else { bytes[0] };
                Some(SyllableQuery::Jianpin { letter })
            } else {
                let keys = crate::lexicon::parse_pinyin_keys(part).ok()?;
                if keys.len() != 1 { return None; }
                Some(SyllableQuery::Full { id: keys[0].id, erhua: keys[0].erhua })
            }
        }).collect();
        let Some(query) = query.filter(|q| !q.is_empty()) else { return true; };
        let mut exact = false;
        self.lexicon.visit(&query, false, &mut |text, _| { exact |= text == word.text; });
        !exact
    }

    /// Rescue only indexed matches of this graph, never inject the personal map
    /// into an unrelated query and never widen the ordinary beam globally.
    fn personal_compatible_paths(&self, graph: &SyllableGraph, lm: &dyn LanguageModel) -> Vec<BeamPath> {
        // Release the personal lock before lexicon/LM work: learning snapshot
        // application locks history/pairs before personal and updates lexicon.
        let picks = match self.personal_picks.read() { Ok(p) => p.clone(), Err(_) => return Vec::new() };
        if picks.is_empty() { return Vec::new(); }
        fn visit(engine: &Engine, graph: &SyllableGraph, lm: &dyn LanguageModel,
            picks: &personal_picks::Picks, pos: usize, edges: &mut Vec<Edge>,
            query: &mut Vec<SyllableQuery>, budget: &mut usize, out: &mut Vec<BeamPath>) {
            if *budget == 0 { return; }
            *budget -= 1;
            for edge in graph.edges_from(pos) {
                if edge.typo || matches!(edge.kind, EdgeKind::Pair { .. }) { continue; }
                edges.push(*edge); query.push(edge.query());
                if edge.end == graph.len() {
                    let completion: usize = edges.iter().map(|e| e.completion as usize).sum();
                    let abbrev = edges.iter().filter(|e| e.is_jianpin()).count();
                    if completion > 0 || abbrev > 0 {
                        // This is an indexed match scan, not a 4096-entry cap:
                        // broad initials may visit many matches. No dictionary
                        // global scan; copy a query's entries only after a hit.
                        let mut has_pick = false;
                        engine.lexicon.visit(query, false, &mut |word, _| { has_pick |= picks.get(word).copied().unwrap_or(0) > 0; });
                        if has_pick {
                            for entry in engine.lexicon.lookup(query).into_iter().filter(|e| picks.get(&e.word).copied().unwrap_or(0) > 0) {
                                if crate::lexicon::is_ext_char(&entry.word) && !engine.config.beam.rare_ext_chars { continue; }
                                let pinyin = entry.keys.iter().map(|key| SyllableQuery::Full { id: key.id, erhua: key.erhua }.display()).collect::<Vec<_>>().join(" ");
                                let lexical_cost = crate::lexicon::freq_cost(entry.freq, engine.lexicon.total_freq());
                                let lm_score = lm.score(None, &entry.word);
                                out.push(BeamPath {
                                    text: entry.word.clone(), pinyin: pinyin.clone(),
                                    words: vec![BeamWord { text: entry.word, pinyin, freq: entry.freq, known: true,
                                        syllable_count: query.len(), jianpin: abbrev > 0, abbrev,
                                        ends_abbrev: edges.last().is_some_and(|e| e.is_jianpin()), typos: 0, swaps: 0,
                                        completion, start: 0, end: graph.len() }],
                                    score: -lexical_cost + engine.config.beam.lm_weight * lm_score,
                                    lm_score, lexical_cost, coverage: 1.0, jianpin: abbrev > 0, typos: 0, completion,
                                });
                            }
                        }
                    }
                } else if query.len() < 16 && engine.lexicon.has_longer(query) {
                    visit(engine, graph, lm, picks, edge.end, edges, query, budget, out);
                }
                query.pop(); edges.pop();
            }
        }
        let mut out = Vec::new();
        visit(self, graph, lm, &picks, 0, &mut Vec::new(), &mut Vec::new(), &mut 4096, &mut out);
        out
    }

    fn personal_exact_paths(
`);
    // Long-tail paths keep their genuine source coverage and reading metadata.
    s.replace('            features: Feature {\n                typo_count: word.typos as f32,\n                typo: if word.typos > 0 { 1.0 } else { 0.0 },\n                ..Feature::default()\n            },\n            consumed: word.end,', `            features: Feature {
                coverage_score: word.end.min(total) as f32 / total.max(1) as f32,
                full_jianpin: if word.jianpin { 1.0 } else { 0.0 },
                prefix_completion: (word.completion as f32).min(3.0),
                fuzzy: self.tail_word_is_fuzzy(&word),
                typo_count: word.typos as f32,
                typo: if word.typos > 0 { 1.0 } else { 0.0 },
                ..Feature::default()
            },
            consumed: word.end,`);
    // Ordinary pinyin custom words retain their old priority when all counts
    // are zero; explicit opaque custom codes still prepend later, unchanged.
    s.replace('        self.promote_personal_frequency(&mut deduped);\n        self.promote_custom(&mut deduped);', '        self.promote_custom(&mut deduped);\n        self.promote_personal_frequency(&mut deduped);');
    s.replace('            self.promote_personal_frequency(&mut merged);\n            self.promote_custom(&mut merged);', '            self.promote_custom(&mut merged);\n            self.promote_personal_frequency(&mut merged);');
    s.replace('        self.promote_personal_frequency(&mut result);\n        self.promote_custom(&mut result);', '        self.promote_custom(&mut result);\n        self.promote_personal_frequency(&mut result);');
    // Preserve the legitimate exact syllable, but rank compatible confirmed
    // prefixes before this early cap, not only after it has lost the pick.
    s.replace('        found.splice(0..0, extra);\n        found.truncate(self.config.max_candidates.max(1));', '        found.splice(0..0, extra);\n        self.promote_personal_frequency(found);\n        found.truncate(self.config.max_candidates.max(1));');
    // The normal beam deliberately expands only a small pool. These legal
    // consonant syllables also need their separate abbreviation tail, with the
    // existing long-tail quota, source metadata, seen set and final cap intact.
    s.replace('        let words = crate::beam::all_first_words(&graph, lexicon, &self.config.beam, max);', `        let mut words = crate::beam::all_first_words(&graph, lexicon, &self.config.beam, max);
        if !self.config.shuangpin && self.config.jianpin_fallback && consonant_syllable_ambiguity(normalized) {
            if let Some(abbreviated) = abbrev_graph(&parsed, graph.has_path_without_typo()) {
                words.extend(crate::beam::all_first_words(&abbreviated, lexicon, &self.config.beam, max));
            }
        }`);
  });
}
