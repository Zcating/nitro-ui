# Brotli decoder subset

Minimal decoder-only subset of [google/brotli](https://github.com/google/brotli)
v1.1.0, copied from `c/dec`, `c/common` and `c/include/brotli` without
modification. Only the streaming decoder (`BrotliDecoderCreateInstance`,
`BrotliDecoderDecompressStream`, `BrotliDecoderDestroyInstance`) is built;
the encoder and CLI tools are not included. Licensed under the MIT license in
`LICENSE`.
