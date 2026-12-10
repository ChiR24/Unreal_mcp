# ms-marco-MiniLM-L-6-v2 (int8, tuned)

The cross-encoder search uses to read its hybrid ranking's first records again beside the request
(`Source/EngineWire/Private/MCP/Gateway/Search/Dense/McpCrossEncoder.h`).

- Model: [cross-encoder/ms-marco-MiniLM-L-6-v2](https://huggingface.co/cross-encoder/ms-marco-MiniLM-L-6-v2), a 6-layer
  MiniLM (Wang et al., "MiniLM", NeurIPS 2020) trained as a passage re-ranker on MS MARCO (Nogueira and Cho, "Passage
  Re-ranking with BERT", 2019), by the Sentence Transformers project. Licence: Apache 2.0.
- Tuned for this catalogue in two passes. First, one pass of binary cross-entropy on pairs of a request a user might
  type and a capability text, each request against the capability it should find (1) and the four capabilities the
  tuned dense encoder puts nearest that are not it (0); the requests are those the dense encoder was tuned on (synthetic
  queries, as in InPars and GPL). Then one listwise pass (softmax cross-entropy over a group, as in ListNet) on written
  requests, each against up to nine of the records search's hybrid ranking puts in its first ten for it, leaving out
  records that do the same job (the same action, an alias, or a summary that names the other). Pairs are
  `[CLS] request [SEP] text [SEP]`, cut to 256 tokens longest side first.
- `model.ewq8`: its BERT, in the dense encoder's layout (`../bge-small-en-v1.5/README.md`), every matrix int8 per output
  row with a float scale. The weights in `McpCrossEncoder.h` were chosen on the development sets with it as int8.
- `head.ewh`: its pooler and classifier as float32: `EWH1`, the hidden size, the pooler's weights (a row per output) and
  bias, the classifier's weights and bias, `END1`. The score is `classifier(tanh(pooler([CLS])))`, one logit.
- Vocabulary: its uncased WordPiece vocabulary is byte for byte bge-small-en-v1.5's, so it is read from
  `../bge-small-en-v1.5/vocab.txt` instead of shipping twice.

Licensed under the Apache License, Version 2.0 (http://www.apache.org/licenses/LICENSE-2.0; its full text is in
`LICENSE` beside this file). Unless required by
applicable law or agreed to in writing, the model is distributed on an "AS IS" BASIS, WITHOUT WARRANTIES OR CONDITIONS
OF ANY KIND, either express or implied. The int8 conversion and the tuning above are changes made to the original.
