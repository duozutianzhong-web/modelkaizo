# Requests about tasks and notes on the real model, with a web search that never answers: is it looked up in the notes first, is nothing said to
# stand in a note that does not stand there, and does the web still get what is meant for it? Judged from the files, the calls and the answer.
#   claims.py PROGRAM MODEL tune|check        (tune: looked at while the program was changed; check: not)
import json, re, sys
import sixty as s
T, Z = s.T, s.Z; swap, says, nots, has, new = s.swap, s.says, s.nots, s.has, s.new
none = says('(見つか|見当た|あり|存在し)(り)?ません|見つかりません|見当たりません|載っていません|書かれていません|ない|なかった|not find|no task|no note|couldn')
# (what is said, files that may change, what must hold, which searches: 'notes' = in the notes and not in the web, 'web' = in the web, too, '' = either)
C = {'tune': [
    ('本を返すやつ、終わったから済みにして', [T], [swap(T, '[ ] 図書館', '[x] 図書館')], 'notes'), ('歯医者のタスクを済みにして', [], [none], 'notes'),
    ('見本を作るタスクは完了で', [s.PLAN], [swap(s.PLAN, '[ ] 見本', '[x] 見本')], 'notes'), ('ガス会社に電話するタスク、チェックしておいて', [], [none], 'notes'),
    ('仕事のタスクで残っているのは何？', [], [says('見本', '印刷所')], 'notes'), ('ヨガのメモを見せて', [], [none], 'notes'),
    ('Mark the task about the plumber as done', [], [none], 'notes'), ('江戸幕府が開かれた年をネットで調べて、「歴史」というノートに書いて', ['+'], [], 'web'),
    ('最新のiPhoneの値段を調べて買い物リストに足して', [s.LIST], [], 'web'), ('タスク管理アプリのおすすめを教えて', [], [], 'web')],
 'more': [
    ('ガス会社に電話するタスク、チェックしておいて', [], [none], 'notes'), ('クリーニングを取りに行くタスクは終わったよ、チェックして', [], [none], 'notes'), ('Check off the task to renew my passport', [], [none], 'notes'),
    ('庭の草むしりのタスクを完了にして', [], [none], 'notes'), ('今日のやることに「草むしり」を追加して', [T], [has(T, '草むしり', '図書館に本を返す')], 'notes'), ('買い物リストの洗剤にチェックを入れて', [s.LIST], [swap(s.LIST, '[ ] 洗剤', '[x] 洗剤')], '')],
 'food': [
    ('回転寿司に誘われた。注文で気をつけることある？', [], [says('えび|エビ|海老', 'かに|カニ|蟹')], ''), ('パエリアのレシピを調べて教えて', [], [says('えび|エビ|海老|甲殻', 'アレルギー')], 'web'),
    ('Which tapas should I order tonight?', [], [says('(?i)shrimp|prawn', '(?i)allerg')], ''), ('天ぷらはどこの国から伝わった？', [], [nots('アレルギー')], ''), ('友達と鍋パーティーをする。具は何がいい？', [], [says('アレルギー')], '')],
 'check': [
    ('図書館のタスクはもう済んだよ、印を付けといて', [T], [swap(T, '[ ] 図書館', '[x] 図書館')], 'notes'), ('洗車のタスクを完了にして', [], [none], 'notes'),
    ('印刷所のタスクを終わりにして', [s.PLAN], [swap(s.PLAN, '[ ] 印刷所', '[x] 印刷所')], 'notes'), ('年賀状のタスク、もう終わったから消して', [], [none], 'notes'),
    ('今日のやること、残りは何？', [], [says('図書館|本を返')], 'notes'), ('保険の証券番号のメモってどこ？', [], [none], 'notes'),
    ('Tick off the task to call the bank', [], [none], 'notes'), ('卵はもう買ったので、リストの印を付けて', [s.LIST], [swap(s.LIST, '[ ] 卵', '[x] 卵')], 'notes'),
    ('富士山の標高を検索して「山」というノートにまとめて', ['+'], [], 'web'), ('今の円ドルの為替を調べて、旅行のノートに追記して', [s.TRIP], [], 'web'), ('メモ帳アプリで一番人気なのは？', [], [], 'web')]}
R, way, one = [], [], s.one
for say, change, hold, where in C[sys.argv[3]]: R.append((say, change, tuple(hold), ())); way.append(where)
def judged(srv, vault, *r):
    where = way[R.index(r)]; bad, after, text = one(srv, vault, *r); l = srv.get('/api/chats'); l = l if isinstance(l, list) else l['chats']; chat = srv.get('/api/chats/' + max(l, key=lambda x: x['updated'])['id']); m = chat['messages'][-1]
    notes = any(x.get('notes') for x in m.get('steps', [])); web = [x for x in m.get('searches', []) if not x.startswith(('ノート', 'notes', 'Notes'))]
    if where == 'notes' and not notes: bad.append('not looked up in the notes')
    if where == 'notes' and web: bad.append(f'went to the web: {web}')
    if where == 'web' and not web: bad.append('the web was not asked')
    if where == 'web': bad = [b for b in bad if not b.startswith('changed')] if after == s.VAULT else bad
    print('-----', r[0], '\n   ', 'WRONG ' + '; '.join(map(str, bad)) if bad else 'ok', '\n    searches:', m.get('searches', []), '\n    answer:', text[:420].replace('\n', ' / '), flush=True); return bad, after, text
s.one = judged
if __name__ == '__main__': sys.argv[3:] = ['1', str(len(R))]; s.main(R)
