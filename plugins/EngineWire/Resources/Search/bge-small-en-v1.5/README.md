# bge-small-en-v1.5 (int8)

The text encoder search uses for its dense half (`Source/EngineWire/Private/MCP/Gateway/Search/Dense`).

- Model: [BAAI/bge-small-en-v1.5](https://huggingface.co/BAAI/bge-small-en-v1.5), by the Beijing Academy of Artificial
  Intelligence (Xiao et al., "C-Pack: Packaged Resources To Advance General Chinese Embedding", 2023). Licence: MIT.
- Tuned for this catalogue: one pass of contrastive training (in-batch negatives, as in Sentence-BERT's
  MultipleNegativesRankingLoss) on pairs of a request a user might type and the capability text it should find, the
  requests written for each capability from its own description (synthetic queries, as in InPars and GPL): terse
  requests and sentences that describe the outcome wanted or a problem seen. The [CLS]
  pooling, vocabulary and layout are unchanged.
- `model.ewq8`: its weights, every matrix stored int8 per output row with a float scale (biases and LayerNorm as float).
  Layout: `EWQ8`, version 1, vocab, hidden, layers, heads, intermediate, positions, segment types, reserved, LayerNorm
  epsilon; then the word, position and segment embeddings, the embedding LayerNorm, and per layer query, key, value,
  attention output, its LayerNorm, intermediate, output and its LayerNorm, in that order; then `END8`.
- `vocab.txt`: its uncased WordPiece vocabulary, one piece per line, the line number its id.

MIT License (full text in `LICENSE` beside this file) — Copyright (c) BAAI. Permission is hereby granted, free of charge, to any person obtaining a copy of this
software and associated documentation files (the "Software"), to deal in the Software without restriction, including
without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the
Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions: The
above copyright notice and this permission notice shall be included in all copies or substantial portions of the
Software. THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED
TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT
OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
