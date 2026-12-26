./go.sh n2 '0.1 1' dev > out/n2_dev.txt 2>&1
export SETS="4 0;4 0.8;4 0.5;4 1;4 0.8 10 0.15 11 0.4;4 0.8 10 0.25 11 0.5;5 0;5 0.6"; ./go.sh n2 '0.1 1' dev >> out/n2_dev.txt 2>&1
