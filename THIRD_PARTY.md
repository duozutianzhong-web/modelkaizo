# Third-party material

The source of the engine contains no third-party code. It does contain the data below, and the released programs contain the libraries of
their compilers.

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

`engine/src/unicode_tables.h` is derived from the Unicode Character Database 16.0.0, Copyright © 1991-2024 Unicode, Inc.,
distributed under the Unicode License (https://www.unicode.org/license.txt).

## Libraries inside the released programs

So that nothing has to be installed first, the released programs carry the libraries every C++ program needs:

- Linux: the GNU C Library (https://www.gnu.org/software/libc/), under the GNU Lesser General Public License 2.1 or later, whose text
  lies next to the program as `LGPL-2.1.txt`; and the runtime libraries of GCC, under the GNU General Public License 3 with the GCC Runtime
  Library Exception. To use another version of them, build the program from the source of the same release: `cmake -S engine -B build
  -DCMAKE_EXE_LINKER_FLAGS=-static && cmake --build build`. They are those of Ubuntu 24.04, where their source is found as well.
- Windows: the runtime libraries of Microsoft Visual C++, under the terms of Visual Studio.

## The Linux kernel of the small PC

The programs carry the kernel that runs in their virtual PC, as a file of its own that is only stored in them and runs apart from them: Linux
6.18.36 (https://www.kernel.org), built for riscv64, under the GNU General Public License 2.0 only, with the Linux syscall note; the text of the
licence lies next to the program as `GPL-2.0.txt`. Its complete source is the file `linux-kernel-sources.tar` of the same release: the archive of
kernel.org, our configuration and the script that builds it. Its first program, `engine/machine/guest.c`, is ours and uses nolibc from the
kernel's `tools/include/nolibc`, under the GNU Lesser General Public License 2.1 or the MIT License.

What else runs in the PC (BusyBox, musl, Python, SQLite and others) is not in the programs: the PC loads it from Alpine Linux
(https://alpinelinux.org) when it is made. The licences are named there with each package.

`engine/tests/machine/riscv-tests.bin` holds programs built from riscv-tests (https://github.com/riscv-software-src/riscv-tests), Copyright (c) 2012-2015,
The Regents of the University of California, under the BSD 3-Clause License in the file `riscv-tests.txt` next to it. They are used for tests only.

## Adobe

Three tables in `web/documents.js` were made from data of Adobe: the names of glyphs and what they mean (`NAMES`, from the Adobe Glyph
List), the characters of Adobe-Japan1 (`JAPAN`, from the mapping resources for PDF), and the order of the standard glyphs of CFF fonts
(`STD`). The licence of these data:

> Copyright 1990-2019 Adobe Systems Incorporated. All rights reserved.
>
> Redistribution and use in source and binary forms, with or without modification, are permitted provided that the following conditions
> are met:
>
> Redistributions of source code must retain the above copyright notice, this list of conditions and the following disclaimer.
>
> Redistributions in binary form must reproduce the above copyright notice, this list of conditions and the following disclaimer in the
> documentation and/or other materials provided with the distribution.
>
> Neither the name of Adobe Systems Incorporated nor the names of its contributors may be used to endorse or promote products derived
> from this software without specific prior written permission.
>
> THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
> LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE
> COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING,
> BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED
> AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT
> OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

The files in `engine/tests/documents` were made for the tests. The two PDFs carry some characters of the IPA Gothic font, as the IPA Font
License allows for documents.
