"""Sealed local re-distillation study. Only synthetic text and frozen, sanitized IDs."""
from __future__ import annotations

import argparse
import hashlib
import json
import random
import unicodedata
from difflib import SequenceMatcher
from pathlib import Path

import regex
from distill_scan_jtd import (DEV, TEST, MODEL_SHA, TOKENIZER_SHA, check, encoder, read,
                              sha, teacher, write)

# Distinct tasks, authored for this experiment. These IDs are frozen BEFORE teaching.
FRESH = {
    "ja": [
        "図書館で借りた本をなくしたときの対応を教えて。",
        "自転車に乗る前の点検項目を三つ挙げて。",
        "なぜ山の頂上では気温が低くなるのでしょうか。",
        "打ち合わせを水曜日に変更する短いメールを書いてください。",
        "風鈴の音を題材に俳句を一句作って。",
        "小学生にもわかる言葉で分数を説明しよう。",
        "靴ひもがほどけにくい結び方はありますか？",
        "昼寝と夜の睡眠にはどんな違いがある？",
        "旅行用の荷物を軽くする工夫を二つ提案して。",
        "人はどうして左右に耳があるのですか。",
        "次の言葉を丁寧な表現に直して。あとで電話するね。",
        "遊園地の開園を知らせる短い宣伝文を考えて。",
        "お米を炊くときに水を吸わせるのはなぜ？",
        "「船」と「星」を使って物語の冒頭を書いてください。",
        "野球で審判は何をするの？",
        "毎朝机の上を片づける習慣をつけたい。",
    ],
    "en": [
        "What keeps a hot air balloon in the sky?",
        "Suggest two ways to make a small balcony feel cozy.",
        "Write a polite note asking a neighbor to turn down the radio.",
        "Compare a violin with a cello for a beginner.",
        "How does a librarian decide where to shelve a new book?",
        "Name three supplies to pack for a picnic in a park.",
        "Complete this story in one sentence. The key began to sing.",
        "Why are some seashells shaped like spirals?",
        "Give me a simple method for folding a paper airplane.",
        "Explain the word 'patience' to a six year old.",
        "What is the main difference between a lake and a pond?",
        "Write a slogan for a shop that repairs old clocks.",
        "How could a school reduce food waste at lunch?",
        "Describe the job of a theater stage manager in plain language.",
        "When would you use a compass instead of a map?",
        "List two reasons a houseplant might wilt despite regular watering.",
    ],
}
TUNE = {
    "ja": [
        "博物館を見学するときの注意点は？", "鳥の羽はどんな役割を果たすの？",
        "春をテーマに二行の詩を書いて。", "手紙の冒頭の挨拶を考えて。",
        "水と油が混ざらない理由を教えて。", "釣りを始めるのに必要な物は何ですか。",
        "街路灯の利点を短くまとめて。", "久しぶりに会う友達に何を話そうか？",
        "台所でできる簡単な科学実験を一つ紹介して。", "人に道を教えるときのコツは？",
        "猫の鳴き声を表す言葉を二つ挙げよう。", "走る前に準備運動をする意味は何？",
        "日本語の文章を速く読むにはどうする？", "お祝いのカードに一言添えてください。",
        "切手を集める趣味の楽しさを説明して。", "温泉と銭湯の違いを教えてください。",
    ],
    "en": [
        "Why is ocean water salty?", "Tell me a tiny story about a lost dog.",
        "What can help me learn a new language?", "Write a friendly welcome for our community garden.",
        "Name two jobs that involve drawing.", "Explain how an elevator works to a child.",
        "Give me a quick recipe for a fruit salad.", "Compare a hotel and a hostel.",
        "What are some benefits of learning to dance?", "How does a refrigerator keep things cool?",
        "List three items a painter might need.", "What's the purpose of a traffic circle?",
        "Write a one-line riddle about an echo.", "Tell me how to sew on a button.",
        "Describe the color purple to a poet.", "What makes a good tour guide?",
    ],
}
PREV_TRAIN = "ba03fac9cec237486b96e2ce0c5cc2efc6a2f6304629e1c87640376ff5b12704"


def synthetic():
    """Independent concepts, with questions and instructions, no retrieved text."""
    pairs = [
        ("bees", "ミツバチ"), ("butterflies", "チョウ"), ("ants", "アリ"), ("dolphins", "イルカ"),
        ("volcanoes", "火山"), ("sunlight", "日光"), ("glaciers", "氷河"), ("sand", "砂"),
        ("clouds", "雲"), ("rivers", "川"), ("soil", "土"), ("comets", "彗星"), ("space", "宇宙"),
        ("fossils", "化石"), ("earthquakes", "地震"), ("stones", "石"), ("fog", "霧"), ("forests", "森"),
        ("mushrooms", "きのこ"), ("grass", "草"), ("gardening", "園芸"), ("apples", "りんご"),
        ("carrots", "ニンジン"), ("corn", "とうもろこし"), ("coconut milk", "ココナッツミルク"),
        ("pasta", "パスタ"), ("soup", "スープ"), ("chocolate", "チョコレート"), ("cheese", "チーズ"),
        ("chopsticks", "箸"), ("coffee", "コーヒー"), ("dinner", "夕食"), ("chess", "チェス"),
        ("tennis", "テニス"), ("swimming", "水泳"), ("football", "サッカー"), ("hiking", "登山"),
        ("skiing", "スキー"), ("a race", "競争"), ("yoga", "ヨガ"), ("photography", "写真"),
        ("sculpture", "彫刻"), ("a concert", "演奏会"), ("opera", "オペラ"), ("drums", "太鼓"),
        ("guitars", "ギター"), ("a movie", "映画"), ("painting", "絵画"), ("architecture", "建築"),
        ("a bakery", "パン屋"), ("a factory", "工場"), ("a bridge", "橋"), ("a train station", "駅"),
        ("a farm", "農場"), ("a shop", "商店"), ("an airport", "空港"), ("a campus", "大学"),
        ("a taxi", "タクシー"), ("a castle", "城"), ("tunnels", "トンネル"), ("roads", "道路"),
        ("railways", "鉄道"), ("trucks", "トラック"), ("buses", "バス"), ("motors", "モーター"),
        ("robots", "ロボット"), ("solar power", "太陽光発電"), ("light bulbs", "電球"),
        ("a microscope", "顕微鏡"), ("cameras", "カメラ"), ("batteries", "電池"), ("mirrors", "鏡"),
        ("lenses", "レンズ"), ("electricity", "電気"), ("recycling", "リサイクル"), ("plastic", "プラスチック"),
        ("cardboard", "段ボール"), ("steel", "鋼鉄"), ("glass", "ガラス"), ("wood", "木材"),
        ("cloth", "布"), ("clay", "粘土"), ("ceramics", "陶器"), ("furniture", "家具"),
        ("an umbrella", "傘"), ("a pencil", "鉛筆"), ("soap", "石けん"), ("candles", "ろうそく"),
        ("a calendar", "カレンダー"), ("a bicycle helmet", "ヘルメット"), ("a blanket", "毛布"),
        ("toys", "おもちゃ"), ("a suitcase", "スーツケース"), ("a suitcase label", "名札"),
        ("a notebook", "ノート"), ("a backpack", "かばん"), ("an invitation", "招待状"),
        ("a birthday", "誕生日"), ("morning", "朝"), ("midnight", "真夜中"), ("a holiday", "休日"),
        ("a festival", "祭り"), ("friendship", "友情"), ("teamwork", "協力"), ("curiosity", "好奇心"),
        ("courage", "勇気"), ("kindness", "優しさ"), ("creativity", "創造力"), ("imagination", "想像力"),
        ("a new idea", "発想"), ("news", "ニュース"), ("a diary", "日記"), ("a fairy tale", "童話"),
        ("history", "歴史"), ("a dictionary", "辞書"), ("a lesson", "授業"), ("geometry", "幾何学"),
        ("numbers", "数"), ("statistics", "統計"), ("algebra", "代数"), ("physics", "物理"),
        ("a puzzle", "パズル"), ("a secret", "謎"), ("a detective", "探偵"), ("an astronaut", "宇宙飛行士"),
        ("an artist", "芸術家"), ("a scientist", "科学者"), ("a cook", "料理人"), ("a pilot", "操縦士"),
        ("a farmer", "農家"), ("a journalist", "記者"), ("a dentist", "歯科医"), ("a sailor", "船員"),
        ("horses", "馬"), ("elephants", "ゾウ"), ("lions", "ライオン"), ("turtles", "亀"),
        ("penguins", "ペンギン"), ("a dragon", "ドラゴン"), ("a rabbit", "ウサギ"), ("a fox", "キツネ"),
        ("islands", "島"), ("caves", "洞窟"), ("canyons", "峡谷"), ("meadows", "草原"),
        ("a rainbow trout", "ニジマス"), ("a lighthouse", "灯台"), ("a snowman", "雪だるま"),
        ("a waterfall", "滝"), ("a pine tree", "松の木"), ("roses", "バラ"), ("wheat", "小麦"),
        ("sunflowers", "ひまわり"), ("a meteor", "流星"), ("a satellite", "人工衛星"),
        ("a telescope", "望遠鏡"), ("a planet", "惑星"), ("gravity", "重力"), ("sound", "音"),
        ("shadows", "影"), ("friction", "摩擦"), ("pressure", "圧力"), ("energy", "エネルギー"),
    ]
    en = ["Tell me about {}.", "What do people find interesting about {}?",
          "What are some facts about {}?", "List three things related to {}.",
          "I have to give a presentation on {}. Where should I start?",
          "In simple words, what can we learn from {}?", "Describe {} in one sentence.",
          "Write a short poem about {}.", "Why would someone study {}?",
          "Give two examples of things associated with {}.",
          "How can I explain {} to my class?", "What is the significance of {}?",
          "Can you suggest a project involving {}?", "Make up a story about {}.",
          "Give a quick introduction to {} for beginners.", "What should I know about {}?"]
    ja = ["{}についてどう思いますか？", "{}に関する豆知識を二つ教えてください。",
          "{}の特徴は何でしょうか。", "{}の面白いところはどこ？",
          "{}をテーマに短い物語を作って。", "{}のことを子ども向けに説明して。",
          "{}にまつわる言葉を三つ挙げて。", "{}について詳しく知りたい。",
          "{}はどんなものですか。", "{}で一句詠んでください。",
          "{}について発表したい。何を調べたらいい？", "{}はなぜ大切なの？",
          "友達に{}を紹介する文章を書いて。", "{}にはどんな歴史があるの？",
          "{}の絵を描くコツは？", "{}を一言で表すと？"]
    rng = random.Random(6791)
    for e, j in pairs:
        for pattern in rng.sample(en, 6):
            yield "en", pattern.format(e)
        for pattern in rng.sample(ja, 5):
            yield "ja", pattern.format(j)


def normalized(s):
    return regex.sub(r"\W", "", unicodedata.normalize("NFKC", s).casefold())


def similar(a, b):
    if 2 * min(len(a), len(b)) < 0.70 * (len(a) + len(b)):
        return False
    match = SequenceMatcher(None, a, b)
    return match.quick_ratio() >= 0.70 and match.ratio() >= 0.70


def freeze(args):
    check(sha(args.old / "train.json") == PREV_TRAIN, "unexpected old examples")
    encode = encoder(args.model, args.tokenizer)
    # Decode previous prompts for duplicate checks only, never decode private records.
    from strata_tokenizer import BYTE_TO_UNICODE
    inv = {s: b for b, s in BYTE_TO_UNICODE.items()}
    voc = {v: k for k, v in read(args.tokenizer)["model"]["vocab"].items()}

    def old_text(ids):
        src = b"".join(bytes(inv[c] for c in voc[i]) for i in ids if i not in (1, 2))
        return src.decode().removeprefix("user\n").removesuffix("\nassistant\n")

    old = read(args.old / "train.json")
    previous = [normalized(old_text(x)) for x, _ in old]
    seen = set(previous)
    fixed = []
    for split in (TEST, DEV, FRESH, TUNE):
        texts = [normalized(t) for group in split.values() for t in group]
        for t in texts:
            check(not any(similar(t, u) for u in previous + fixed), "split overlap " + t)
        fixed.extend(texts)
    pool = []
    for lang, t in synthetic():
        key = normalized(t)
        if key in seen or any(similar(key, u) for u in fixed):
            continue
        seen.add(key)
        pool.append((lang, encode(t)))
    random.Random(6691).shuffle(pool)
    holdout = {lang: [encode(t) for t in g] for lang, g in FRESH.items()}
    dev = {lang: [encode(t) for t in g] for lang, g in TUNE.items()}
    prompts = [x for _, x in pool] + [x for x, _ in old]
    protected = sum(holdout.values(), []) + sum(dev.values(), [])
    check(len({tuple(x) for x in protected + prompts}) == len(protected + prompts), "token collision")
    check(max(len(x) for x in protected + prompts) <= 190, "oversized prompt")
    args.out.mkdir(parents=True, exist_ok=True)
    for name, data in [("fresh", holdout), ("tune", dev), ("pool", pool)]:
        dest = args.out / (name + ".json")
        check(not dest.exists(), "refusing to replace split")
        write(dest, data)
    protocol = dict(sha256={k: sha(args.out / (k + ".json")) for k in ("fresh", "tune", "pool")},
                    n_new=len(pool), n_original=len(old), original_sha=PREV_TRAIN, model=MODEL_SHA,
                    tokenizer=TOKENIZER_SHA, teacher=sha(args.exe), seed=6791, shuffle=6691,
                    fresh_per_language=16, validation_per_language=16, threshold=0.70,
                    metrics=["greedy ID/length/stop exact", "accepted/offered", "covered/rounds",
                             "nonempty ahead reused", "median decode and prefill t/s"],
                    limit=64, trials=4, previous_limit=32, filter="NFKC alnum casefold SequenceMatcher")
    write(args.out / "frozen.json", protocol)
    print(protocol)


def collect(args):
    protocol = read(args.out / "frozen.json")
    for name, digest in protocol["sha256"].items():
        check(sha(args.out / (name + ".json")) == digest, "split changed")
    check(sha(args.exe) == protocol["teacher"], "teacher changed")
    pool = [(lang, ids) for lang, ids in read(args.out / "pool.json")]
    tune = read(args.out / "tune.json")
    dev = [(lang, x) for lang, group in tune.items() for x in group]
    for part, rows in (("valid", dev), ("teach", pool)):
        combined = []
        for i in range(0, len(rows), 96):
            batch = rows[i:i + 96]
            dest = args.out / f"{part}_{i:04}.json"
            if not dest.exists():
                y = teacher(args, [x for _, x in batch])
                write(dest, [(lang, x, ids) for (lang, x), ids in zip(batch, y)])
            data = read(dest)
            check([(lang, x) for lang, x, _ in data] == batch, "teacher mismatch")
            check(all(y and all(0 <= t < 49152 for t in y) for _, _, y in data), "invalid teacher")
            combined.extend(data)
            print(part, len(combined), sum(len(y) for _, _, y in combined), flush=True)
        write(args.out / (part + ".json"), combined)


if __name__ == "__main__":
    p = argparse.ArgumentParser()
    p.add_argument("stage", choices=["freeze", "collect"])
    p.add_argument("--exe", type=Path, default=Path("reuse/base.exe"))
    p.add_argument("--model", type=Path, default=Path("smol135.gguf"))
    p.add_argument("--tokenizer", type=Path, default=Path("smol_tokenizer.json"))
    p.add_argument("--old", type=Path, default=Path("distill"))
    p.add_argument("--out", type=Path, default=Path("reuse/data"))
    p.add_argument("--device", type=int, choices=[0, 1], default=0)
    a = p.parse_args()
    check(sha(a.model) == MODEL_SHA and sha(a.tokenizer) == TOKENIZER_SHA, "model mismatch")
    (freeze if a.stage == "freeze" else collect)(a)
