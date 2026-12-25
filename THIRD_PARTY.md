# Third-party material

The engine contains no third-party code. It does contain the following data.

## ggml / llama.cpp

The codebook tables in `engine/src/iq_tables.h`, which define the IQ2 and IQ3 file formats, and the value tables of the IQ4 formats
come from ggml (https://github.com/ggml-org/llama.cpp), under this licence:

> MIT License
>
> Copyright (c) 2023-2026 The ggml authors
>
> Permission is hereby granted, free of charge, to any person obtaining a copy
> of this software and associated documentation files (the "Software"), to deal
> in the Software without restriction, including without limitation the rights
> to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
> copies of the Software, and to permit persons to whom the Software is
> furnished to do so, subject to the following conditions:
>
> The above copyright notice and this permission notice shall be included in all
> copies or substantial portions of the Software.
>
> THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
> IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
> FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
> AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
> LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
> OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
> SOFTWARE.

`engine/tests/tiny/expected.json` holds tokens that llama.cpp produced for random models. llama.cpp and the `gguf` Python package are
used for tests only and are not part of the program.

## Unicode

`engine/src/unicode_tables.h` is derived from the Unicode Character Database 15.1.0, Copyright © 1991-2023 Unicode, Inc.,
distributed under the Unicode License (https://www.unicode.org/license.txt).
