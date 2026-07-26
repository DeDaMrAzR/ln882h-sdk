#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
协议代码生成器：从 协议schema.yaml 生成 BLE 侧 C 组帧/解析骨架。

依赖: PyYAML  (pip install pyyaml)
用法: python gen_protocol.py [协议schema.yaml]
输出: protocol_gen.h / protocol_gen.c

生成内容:
  · CMD_xxx 宏定义
  · 每条指令的 payload 结构体 + pack/unpack 函数
  · Modbus CRC-16、通用组帧 protocol_build_frame、通用拆帧 protocol_parse_frame
  · 分发函数 protocol_dispatch（按 cmd 调用对应 unpack，留 TODO 给应用层）
"""
import sys

try:
    import yaml
except ImportError:
    print("[ERR] 需要 PyYAML，请先执行: pip install pyyaml", file=sys.stderr)
    sys.exit(1)

SCHEMA = sys.argv[1] if len(sys.argv) > 1 else "协议schema.yaml"

# C 类型映射
CTYPE = {"u8": "uint8_t", "u16le": "uint16_t", "u32le": "uint32_t", "bitmask": "uint8_t"}

with open(SCHEMA, "r", encoding="utf-8") as f:
    schema = yaml.safe_load(f)

types = schema.get("types", {})


def field_kind_bytes(fld):
    """返回 (kind, nbytes)。优先 ble 块，其次 type 引用。"""
    if "type" in fld:  # 复用类型引用
        t = types[fld["type"]]
        return t["kind"], t["bytes"]
    ble = fld.get("ble", {})
    return ble.get("kind"), ble.get("bytes", 0)


def is_special(fld):
    """含 ascii const 或 transform 的字段（如握手）需手工处理，跳过自动生成。"""
    ble = fld.get("ble", {})
    return ("const" in ble) or ("transform" in ble)


def primary_fields(cmd):
    """取用于生成结构体的字段列表：payload 非空用 payload，否则用 response。"""
    payload = cmd.get("payload") or []
    if payload:
        return payload
    return cmd.get("response") or []


# ---------- 收集可生成指令 ----------
gen_cmds = []          # (cmd_hex, id, fields)
manual_cmds = []       # 需手工处理（握手等）
for cmd in schema.get("commands", []):
    cid = cmd["id"]
    fields = primary_fields(cmd)
    if any(is_special(f) for f in fields):
        manual_cmds.append((cmd["cmd"], cid))
        continue
    gen_cmds.append((cmd["cmd"], cid, fields))

# ========== 生成 .h ==========
H = []
H.append("/* 自动生成，请勿手工编辑。由 gen_protocol.py 从 %s 生成。 */" % SCHEMA)
H.append("#ifndef __PROTOCOL_GEN_H__")
H.append("#define __PROTOCOL_GEN_H__")
H.append("#include <stdint.h>")
H.append("")
H.append("/* ===== 帧常量 ===== */")
H.append("#define PROTO_FRAME_HEADER_DOWN 0xA0")
H.append("#define PROTO_FRAME_HEADER_UP   0xA1")
H.append("")
H.append("/* ===== CMD 宏 ===== */")
for cmd in schema.get("commands", []):
    H.append("#define CMD_%-22s 0x%02X" % (cmd["id"], cmd["cmd"]))
H.append("")
H.append("/* ===== payload 结构体 ===== */")
seen = set()
for _, cid, fields in gen_cmds:
    if cid in seen:
        continue
    seen.add(cid)
    H.append("typedef struct {")
    for fld in fields:
        kind, _ = field_kind_bytes(fld)
        H.append("    %-10s %s;" % (CTYPE.get(kind, "uint8_t"), fld["name"]))
    H.append("} %s_t;" % cid.lower())
    H.append("")

H.append("/* ===== 通用帧处理 ===== */")
H.append("uint16_t protocol_crc16(const uint8_t *buf, uint32_t len);")
H.append("uint16_t protocol_build_frame(uint8_t cmd, const uint8_t *payload, uint8_t payload_len, uint8_t *out);")
H.append("int      protocol_parse_frame(const uint8_t *frame, uint16_t frame_len, uint8_t *cmd, const uint8_t **payload, uint8_t *payload_len);")
H.append("int      protocol_dispatch(const uint8_t *frame, uint16_t frame_len);")
H.append("")
H.append("/* ===== 各指令 pack/unpack ===== */")
for _, cid, fields in gen_cmds:
    n = sum(field_kind_bytes(f)[1] for f in fields)
    H.append("uint8_t %s_pack(const %s_t *p, uint8_t *out);   /* -> 写入字节数 */" % (cid.lower(), cid.lower()))
    H.append("int     %s_unpack(const uint8_t *in, uint8_t len, %s_t *p);  /* 0=ok, -1=过短 */" % (cid.lower(), cid.lower()))
H.append("")
for hexc, cid in manual_cmds:
    H.append("/* CMD_%s (0x%02X): 含 const/transform 字段，需手工处理（如握手） */" % (cid, hexc))
H.append("")
H.append("#endif /* __PROTOCOL_GEN_H__ */")

# ========== 生成 .c ==========
C = []
C.append("/* 自动生成，请勿手工编辑。由 gen_protocol.py 从 %s 生成。 */" % SCHEMA)
C.append('#include "protocol_gen.h"')
C.append('#include <string.h>')
C.append("")
C.append("/* Modbus CRC-16: poly=0xA001, init=0xFFFF, 小端序 */")
C.append("uint16_t protocol_crc16(const uint8_t *pbuff, uint32_t len) {")
C.append("    uint16_t crc = 0xFFFF;")
C.append("    uint16_t poly[2] = {0x0000, 0xA001};")
C.append("    for (uint32_t j = len; j > 0; j--) {")
C.append("        uint8_t ds = *pbuff++;")
C.append("        for (int i = 0; i < 8; i++) {")
C.append("            crc = (crc >> 1) ^ poly[(crc ^ ds) & 1];")
C.append("            ds >>= 1;")
C.append("        }")
C.append("    }")
C.append("    return crc;")
C.append("}")
C.append("")
C.append("/* 组帧: [0xA0][cmd][len][payload][crc_lo][crc_hi]，返回总长 */")
C.append("uint16_t protocol_build_frame(uint8_t cmd, const uint8_t *payload, uint8_t payload_len, uint8_t *out) {")
C.append("    uint16_t i = 0;")
C.append("    out[i++] = PROTO_FRAME_HEADER_DOWN;")
C.append("    out[i++] = cmd;")
C.append("    out[i++] = payload_len;")
C.append("    if (payload_len && payload) memcpy(&out[i], payload, payload_len);")
C.append("    i += payload_len;")
C.append("    uint16_t crc = protocol_crc16(out, i);")
C.append("    out[i++] = (uint8_t)(crc & 0xFF);")
C.append("    out[i++] = (uint8_t)(crc >> 8);")
C.append("    return i;")
C.append("}")
C.append("")
C.append("/* 拆帧: 校验帧头+CRC，输出 cmd / payload / payload_len。0=成功，<0=错误 */")
C.append("int protocol_parse_frame(const uint8_t *frame, uint16_t frame_len, uint8_t *cmd, const uint8_t **payload, uint8_t *payload_len) {")
C.append("    if (frame_len < 5) return -1;")
C.append("    if (frame[0] != PROTO_FRAME_HEADER_DOWN && frame[0] != PROTO_FRAME_HEADER_UP) return -2;")
C.append("    uint8_t plen = frame[2];")
C.append("    if (frame_len != (uint16_t)(3 + plen + 2)) return -3;")
C.append("    uint16_t calc = protocol_crc16(frame, 3 + plen);")
C.append("    uint16_t got  = (uint16_t)frame[3 + plen] | ((uint16_t)frame[3 + plen + 1] << 8);")
C.append("    if (calc != got) return -4;")
C.append("    *cmd = frame[1];")
C.append("    *payload = frame + 3;")
C.append("    *payload_len = plen;")
C.append("    return 0;")
C.append("}")
C.append("")

# pack/unpack per command
seen = set()
for _, cid, fields in gen_cmds:
    if cid in seen:
        continue
    seen.add(cid)
    fn = cid.lower()
    nbytes = sum(field_kind_bytes(f)[1] for f in fields)
    # pack
    C.append("uint8_t %s_pack(const %s_t *p, uint8_t *out) {" % (fn, fn))
    C.append("    uint8_t *o = out;")
    for fld in fields:
        kind, nb = field_kind_bytes(fld)
        nm = fld["name"]
        if kind in ("u8", "bitmask"):
            C.append("    *o++ = p->%s;" % nm)
        elif kind == "u16le":
            C.append("    *o++ = (uint8_t)(p->%s & 0xFF);" % nm)
            C.append("    *o++ = (uint8_t)(p->%s >> 8);" % nm)
        elif kind == "u32le":
            C.append("    *o++ = (uint8_t)(p->%s & 0xFF);" % nm)
            C.append("    *o++ = (uint8_t)(p->%s >> 8);" % nm)
            C.append("    *o++ = (uint8_t)(p->%s >> 16);" % nm)
            C.append("    *o++ = (uint8_t)(p->%s >> 24);" % nm)
    C.append("    return (uint8_t)(o - out);")
    C.append("}")
    C.append("")
    # unpack
    C.append("int %s_unpack(const uint8_t *in, uint8_t len, %s_t *p) {" % (fn, fn))
    C.append("    if (len < %d) return -1;" % nbytes)
    for fld in fields:
        kind, nb = field_kind_bytes(fld)
        nm = fld["name"]
        if kind in ("u8", "bitmask"):
            C.append("    p->%s = *in++;" % nm)
        elif kind == "u16le":
            C.append("    p->%s = (uint16_t)in[0] | ((uint16_t)in[1] << 8); in += 2;" % nm)
        elif kind == "u32le":
            C.append("    p->%s = (uint32_t)in[0] | ((uint32_t)in[1] << 8) | ((uint32_t)in[2] << 16) | ((uint32_t)in[3] << 24); in += 4;" % nm)
    C.append("    return 0;")
    C.append("}")
    C.append("")

# dispatch
C.append("/* 分发：校验帧后按 cmd 调用对应 unpack；应用逻辑在此 TODO 处实现 */")
C.append("int protocol_dispatch(const uint8_t *frame, uint16_t frame_len) {")
C.append("    uint8_t cmd; const uint8_t *payload; uint8_t payload_len;")
C.append("    int r = protocol_parse_frame(frame, frame_len, &cmd, &payload, &payload_len);")
C.append("    if (r != 0) return r;")
C.append("    switch (cmd) {")
seen = set()
for _, cid, fields in gen_cmds:
    if cid in seen:
        continue
    seen.add(cid)
    fn = cid.lower()
    C.append("    case CMD_%s: {" % cid)
    C.append("        %s_t s;" % fn)
    C.append("        if (%s_unpack(payload, payload_len, &s) == 0) {" % fn)
    C.append("            (void)s; /* TODO: 应用层处理 */")
    C.append("        }")
    C.append("        break;")
    C.append("    }")
C.append("    default:")
C.append("        break;  /* 未知/手工指令（握手、配网等），另行处理 */")
C.append("    }")
C.append("    return 0;")
C.append("}")

# 写文件
with open("protocol_gen.h", "w", encoding="utf-8") as f:
    f.write("\n".join(H) + "\n")
with open("protocol_gen.c", "w", encoding="utf-8") as f:
    f.write("\n".join(C) + "\n")

print("[OK] 生成 protocol_gen.h / protocol_gen.c")
print("     可生成指令 %d 条，手工处理（握手等）%d 条" % (len({c[1] for c in gen_cmds}), len(manual_cmds)))
