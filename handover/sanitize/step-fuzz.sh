# compiles the parsers with coverage and links them in front of the library of the sanitizer build
cd /tmp/claude-0/s/353313142956/scratchpad/sanitize; mkdir -p fz; F="-std=c++20 -O1 -g1 -march=x86-64-v2 -Itree/engine/src -Iasan -Iasan/generated -fsanitize=address,undefined,float-cast-overflow -fno-sanitize=vptr -fno-omit-frame-pointer"
gcc -O2 -c cov.c -o fz/cov.o || exit 1
for f in json gguf pack web_search recall tokenizer chat_format chat platform block_memory open_model state_file; do [ -f tree/engine/src/$f.cpp ] && [ ! fz/$f.o -nt tree/engine/src/$f.cpp ] && echo "ccache g++ $F -fsanitize-coverage=trace-pc -c tree/engine/src/$f.cpp -o fz/$f.o"; done > fz/todo
[ fz/fuzz.o -nt fuzz.cpp -a fz/fuzz.o -nt tree/engine/src/server.cpp ] || echo "ccache g++ $F -c fuzz.cpp -o fz/fuzz.o" >> fz/todo
xargs -P2 -I{} sh -c '{}' < fz/todo || exit 1
g++ $F fz/*.o asan/libmk.a -o fuzz -lpthread -ldl
