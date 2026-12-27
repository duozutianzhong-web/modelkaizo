# Does one version of a model write worse Japanese than another? stories.py PROGRAM OUT.json MODEL [FIRST LAST]: ten story orders with fixed seeds, the settings a new page has
import json, os, subprocess, sys, tempfile, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__))); from tools import *
O = [
 '塩の結晶でできた砂漠の町を舞台に、井戸番の老人トガ、孫娘のリノ、流れの測量士サヘル、町長のグムラが出てくる物語を書いて。井戸の水が急に甘くなった日の話。会話を多めに。1500字くらい。',
 '空に浮かぶ島々を郵便船で回る世界の短編を書いて。船長のイオナ、見習いのペック(語尾が「〜っす」)、機関士のドーラ、密航してきた少年ヤン、灯台守のオルム。嵐の夜に一通の手紙だけが光る話。1500字くらいで、会話を中心に。',
 '地下鉄の線路の下にある、もう一つの駅を舞台にした物語。駅員の三崎、迷い込んだ会社員の倉田、切符を売る猫背の女・夜子、いつも寝ている老人の源さん。倉田が帰りの切符を探す。会話多めで1500字ほど。',
 '山奥の硝子職人の村の話を書いて。親方の巌、弟子の千種、関西弁をしゃべる行商人の辰、隣村から来た目の見えない少女の小夜、村長。千種が初めて作った風鈴が割れてしまう。1500字くらい。登場人物の会話をしっかり入れて。',
 '宇宙の果ての修理工場が舞台。工場長のベルダ、口数の少ない整備士カイ、おしゃべりな新人ミント(「〜っす」と話す)、客の老婦人ノーラ、古い船の人工知能ロク。直しても直しても動かない船の話。会話を入れて1500字くらいで。',
 '冬が終わらない王国の物語。薪を配る役人のハルク、仕立て屋のエダ、エダの弟で病気のルカ、旅の楽師フィン、城の門番のボルグ。春を呼ぶ歌の最後の一節が見つからない。少し切ない話で、1500字くらい、会話も。',
 '海辺の古い銭湯を続ける家族の話。祖母のたえ、父の修一、高校生の凪、東北の言葉で話す常連の権蔵さん、東京から来た建築士の白石。銭湯を閉める最後の日の話を、会話多めで1500字ほどで書いて。',
 '影を売り買いする市場を舞台に、不気味な物語を書いて。影屋の主人クロウ、影をなくした青年トオル、値切るのがうまい少女ベニ、市場の見張りの双子アとウン。トオルが自分の影を見つけるが、別の人についている。1500字くらい、会話を入れて。',
 '巨大な樹の上にある学校の話。教師のモナ、落ちこぼれの生徒ジグ、優等生のセラ、用務員のハチロウ(九州弁)、しゃべる梟のホロ。葉が一枚も落ちなくなった秋の一日。1500字くらいで、会話をたくさん入れて。',
 '砂時計を作る街で事件が起きる短編を書いて。刑事の榊、助手の若葉、時計職人のヴェルナー、その弟子の凛、情報屋のスズメ(軽い口調で「〜っす」)、市場のおかみのドロテ。街じゅうの砂時計が同じ時刻に止まる。1500字くらい、会話を中心に。']
program, out, model = os.path.abspath(sys.argv[1]), sys.argv[2], sys.argv[3]; first, last = (int(x) for x in (sys.argv[4:6] or (0, len(O)))); done = []
def start(s):
    s.p = subprocess.Popen(s.how, stdout=s.said, stderr=s.said, env=s.env)
    while s.p.poll() is None:
        try: s.get('/api/status'); return
        except OSError: time.sleep(0.5)
    raise RuntimeError(s.words())
Server.start = start
with tempfile.TemporaryDirectory(ignore_cleanup_errors=True, dir=os.path.dirname(os.path.abspath(out))) as d:
    with Server(program, model, d, '--ram', '5', '--search', 'off', threads=4) as s:
        for i in range(first, last):
            t = time.time(); a = Answer(list(s.listen('/api/send', {'text': O[i], 'options': {'effort': 'off', 'seed': 1000 + i, 'max_tokens': 3000, 'notes': False, 'one_script': False}})))
            done.append({'i': i, 'text': a.text, 'end': a.done, 'seconds': round(time.time() - t)}); json.dump(done, open(out, 'w'), ensure_ascii=False, indent=1); print(i, len(a.text), 'characters', done[-1]['seconds'], 's', time.strftime('%H:%M:%S', time.gmtime()), flush=True)
