#!/bin/bash
# profile of three starts
S=/tmp/claude-0/s/353313142956/scratchpad; cd $S/startup; B=$S/startup/prof/build/modelkaizo; M=/home/user/models/qwen4/model.mkp; P=8210; D=$S/startup/c1; mkdir -p $D; for x in $S/chats/.start-*; do ln -sfn $x $D/$(basename $x); done
start() { MK_TR=$S/startup/$1.tr $B serve $M --ram 5 --ctx 200000 --port $P --dir $D & pid=$!; python3 ready.py $P; }
finish() { kill $pid; wait $pid 2>/dev/null; }
echo "### start 1: search on"; start t1
c=$(python3 say.py $P "" 1 60 "三平方の定理をわかりやすく説明して"); echo "# same again in a new chat, warm"; d=$(python3 say.py $P "" 1 60 "味噌汁の作り方を教えて"); python3 say.py $P $c 0 60 "もう少し詳しく"; finish
echo "### start 2: new chat, search off"; start t2; e=$(python3 say.py $P "" 0 60 "Pythonで素数を列挙する関数を書いて"); finish
echo "### start 3: an old chat"; start t3; python3 say.py $P $c 0 60 "三角形が直角でないときはどうなる?"; finish
echo "### start 4: new chat, search on"; start t4; python3 say.py $P "" 1 60 "俳句を三つ作って"; finish
rm -rf $D
