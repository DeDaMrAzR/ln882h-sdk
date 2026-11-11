import re

path = r"c:\work_layne\custom\duka\code\project\mqtt_http_example\app\app_weather.c"
src = open(path, encoding="ascii").read()
expected = ["晴", "晴间多云", "多云", "阴", "雾", "毛毛雨", "冻毛毛雨", "雨", "冻雨",
            "雪", "米雪", "阵雨", "阵雪", "雷阵雨", "雷阵雨伴冰雹", "未知"]
i = 0
for m in re.finditer(r'return "((?:\\\d{3})+)"', src):
    octs = re.findall(r"\\(\d{3})", m.group(1))
    print("DEBUG octs:", octs)
    b = bytes(int(x, 8) for x in octs)
    txt = b.decode("utf-8")
    exp = expected[i] if i < len(expected) else "?"
    mark = "OK" if txt == exp else ">>> WRONG (want %s)" % exp
    print("case[%02d] bytes=%s -> %r %s" % (i, b.hex(" "), txt, mark))
    i += 1
