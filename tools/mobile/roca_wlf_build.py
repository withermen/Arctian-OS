#!/usr/bin/env python3
"""
roca_wlf_build.py — Arctian Mobile Roca (.rca) -> ARM64 (.wlf) Compiler Bridge

Pipeline:
  1. Validates .rca source (and imports) with the real Roca compiler (`roca.exe check`).
  2. Emits optimized Roca IR via `roca.exe build --freestanding --emit-ir`.
  3. Lowers Roca IR into freestanding C11.
  4. Cross-compiles the lowered C + `mobile_roca_shim.c` with `aarch64-linux-gnu-gcc`
     (via WSL on Windows if not directly in PATH) to an EL0 Ring-3 AArch64 ELF64 binary.
  5. Packs and signs the ELF64 binary into `build/mobile/apps/<app>-aarch64.wlf`
     using `store/common/wlflib.py` (exact WLF1 + WLF_FLAG_RING3_ELF + RSA-2048 format).
"""
import argparse
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile


DEFAULT_ROCA_PATHS = [
    r"C:\Projects\roca\build\roca.exe",
    "roca.exe",
    "roca",
]

SIGNED_TYPES = {"i8", "i16", "i32", "i64"}
UNSIGNED_TYPES = {"u8", "u16", "u32", "u64", "ptr", "bool"}

C_TYPE_MAP = {
    "i8": "int8_t",
    "i16": "int16_t",
    "i32": "int32_t",
    "i64": "int64_t",
    "u8": "uint8_t",
    "u16": "uint16_t",
    "u32": "uint32_t",
    "u64": "uint64_t",
    "bool": "uint8_t",
    "ptr": "uintptr_t",
    "void": "void",
    "f32": "float",
    "f64": "double",
}

DEFAULT_MOBILE_ICON_SVG = (
    '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 48 48">'
    '<rect x="4" y="4" width="40" height="40" rx="11" fill="#10141E" stroke="#38BDF8" stroke-width="2"/>'
    '<rect x="13" y="12" width="22" height="24" rx="4" fill="#1A2132" stroke="#38BDF8" stroke-width="1.6"/>'
    '<path d="M18 19h12M18 24h12M18 29h8" stroke="#EEF0F6" stroke-width="2" stroke-linecap="round"/>'
    '<circle cx="34" cy="14" r="3" fill="#10B981"/>'
    '</svg>'
).encode("utf-8")


def find_repo_root() -> str:
    # tools/mobile/roca_wlf_build.py -> repo root
    return os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))


def find_roca_exe(explicit: str = "") -> str:
    cands = [explicit] if explicit else []
    env_roca = os.environ.get("ROCA_BIN", "").strip()
    if env_roca:
        cands.append(env_roca)
    cands.extend(DEFAULT_ROCA_PATHS)
    for c in cands:
        if not c:
            continue
        if os.path.isfile(c):
            return os.path.abspath(c)
        w = shutil.which(c)
        if w:
            return w
    raise SystemExit("HATA: roca.exe bulunamadi (--roca ile belirtin)")


def win_to_wsl_path(p: str) -> str:
    ap = os.path.abspath(p).replace("\\", "/")
    m = re.match(r"^([A-Za-z]):/(.*)$", ap)
    if m:
        return f"/mnt/{m.group(1).lower()}/{m.group(2)}"
    return ap


# ------------------------------------------------------------------
# Roca IR Parser
# ------------------------------------------------------------------

def rejoin_ir_logical_lines(text: str):
    """Roca's ir_dump prints literal newlines inside string constants; rejoin them."""
    raw_lines = text.splitlines()
    logical = []
    buf = ""
    in_str = False
    for line in raw_lines:
        if not in_str:
            buf = line
        else:
            buf += "\n" + line
        i = 0
        in_str_now = False
        while i < len(buf):
            ch = buf[i]
            if ch == "\\" and in_str_now and i + 1 < len(buf):
                i += 2
                continue
            if ch == '"':
                in_str_now = not in_str_now
            i += 1
        in_str = in_str_now
        if not in_str:
            logical.append(buf)
            buf = ""
    if buf:
        logical.append(buf)
    return logical


def split_top_level_args(s: str):
    """Split comma-separated IR operands respecting quotes."""
    args = []
    cur = []
    in_str = False
    i = 0
    while i < len(s):
        ch = s[i]
        if ch == "\\" and in_str and i + 1 < len(s):
            cur.append(ch)
            cur.append(s[i + 1])
            i += 2
            continue
        if ch == '"':
            in_str = not in_str
            cur.append(ch)
        elif ch == "," and not in_str:
            tok = "".join(cur).strip()
            if tok:
                args.append(tok)
            cur = []
        else:
            cur.append(ch)
        i += 1
    tail = "".join(cur).strip()
    if tail:
        args.append(tail)
    return args


def parse_ir_module(ir_text: str):
    lines = rejoin_ir_logical_lines(ir_text)
    globals_list = []
    externs = []
    funcs = []
    cur_fn = None

    re_global = re.compile(
        r'^global\s+(const|mut)\s+@([A-Za-z0-9_.]+)\s*:\s*([a-z0-9_]+)\s*\((.*)\)$'
    )
    re_fn_hdr = re.compile(
        r'^((?:@(?:export|inline)\s+|extern\s+)*)fn\s+@([A-Za-z0-9_.]+)\(params=(\d+),\s*locals=(\d+)\)\s*->\s*([a-z0-9_]+)\s*(;|{)?$'
    )

    for raw in lines:
        s = raw.strip()
        if not s:
            continue

        mg = re_global.match(s)
        if mg and cur_fn is None:
            mut_kind, name, ir_type, meta_str = mg.groups()
            sz_m = re.search(r'\bsize=(\d+)', meta_str)
            al_m = re.search(r'\balign=(\d+)', meta_str)
            init_m = re.search(r'\binit=(-?\d+)', meta_str)
            sec_m = re.search(r'\bsection="([^"]*)"', meta_str)
            globals_list.append({
                "name": name,
                "is_const": (mut_kind == "const"),
                "type": ir_type,
                "size": int(sz_m.group(1)) if sz_m else 8,
                "align": int(al_m.group(1)) if al_m else 8,
                "has_init": bool(init_m),
                "init_int": int(init_m.group(1)) if init_m else 0,
                "section": sec_m.group(1) if sec_m else None,
            })
            continue

        mf = re_fn_hdr.match(s)
        if mf and cur_fn is None:
            attrs_str, name, params_n, locals_n, ret_type, trailer = mf.groups()
            fn_obj = {
                "name": name,
                "params": int(params_n),
                "locals": int(locals_n),
                "ret_type": ret_type,
                "is_export": ("@export" in attrs_str),
                "is_inline": ("@inline" in attrs_str),
                "is_extern": ("extern" in attrs_str) or (trailer == ";"),
                "instrs": [],
            }
            if fn_obj["is_extern"]:
                externs.append(fn_obj)
            else:
                cur_fn = fn_obj
            continue

        if cur_fn is not None:
            if s == "}":
                funcs.append(cur_fn)
                cur_fn = None
                continue
            cur_fn["instrs"].append(parse_ir_instr(s))

    return globals_list, externs, funcs


def parse_ir_instr(line: str):
    if re.match(r'^L\d+:$', line):
        return {"op": "label", "label": line[:-1]}

    if line.startswith("asm "):
        return {"op": "asm", "raw": line}

    if line == "ret":
        return {"op": "ret", "type": "void", "arg": None}

    m_ret = re.match(r'^ret\.([a-z0-9_]+)\s+(.+)$', line)
    if m_ret:
        return {"op": "ret", "type": m_ret.group(1), "arg": m_ret.group(2).strip()}

    m_jmp = re.match(r'^jmp\s+(L\d+)$', line)
    if m_jmp:
        return {"op": "jmp", "label": m_jmp.group(1)}

    m_jcc = re.match(r'^(jz|jnz)\s+(.+),\s*(L\d+)$', line)
    if m_jcc:
        return {"op": m_jcc.group(1), "cond": m_jcc.group(2).strip(), "label": m_jcc.group(3)}

    if line.startswith("store"):
        m_st = re.match(r'^store(\.volatile)?\.([a-z0-9_]+)\s+(.+)$', line)
        if not m_st:
            raise ValueError(f"Tanimlanamayan store IR komutu: {line}")
        parts = split_top_level_args(m_st.group(3))
        return {
            "op": "store",
            "volatile": bool(m_st.group(1)),
            "type": m_st.group(2),
            "addr": parts[0],
            "val": parts[1],
        }

    # Assignment or bare call
    dst = None
    rhs = line
    # Careful: '=' might appear inside a string literal in a void call!
    in_str = False
    eq_pos = -1
    for idx, ch in enumerate(line):
        if ch == "\\" and in_str:
            continue
        if ch == '"':
            in_str = not in_str
        elif ch == "=" and not in_str:
            eq_pos = idx
            break
    if eq_pos > 0:
        lhs = line[:eq_pos].strip()
        if re.match(r'^(v\d+|loc\d+)$', lhs):
            dst = lhs
            rhs = line[eq_pos + 1:].strip()

    m_call = re.match(r'^call\.([a-z0-9_]+)\s+@([A-Za-z0-9_.]+)\((.*)\)$', rhs, re.DOTALL)
    if m_call:
        arg_str = m_call.group(3).strip()
        args = split_top_level_args(arg_str) if arg_str else []
        return {
            "op": "call",
            "dst": dst,
            "type": m_call.group(1),
            "callee": m_call.group(2),
            "args": args,
        }

    m_icall = re.match(r'^call_indirect\.([a-z0-9_]+)\s+([^(]+)\((.*)\)$', rhs, re.DOTALL)
    if m_icall:
        arg_str = m_icall.group(3).strip()
        args = split_top_level_args(arg_str) if arg_str else []
        return {
            "op": "call_indirect",
            "dst": dst,
            "type": m_icall.group(1),
            "callee": m_icall.group(2).strip(),
            "args": args,
        }

    m_op = re.match(r'^([a-z_]+?)(\.volatile)?\.([a-z0-9_]+)\s+(.+)$', rhs, re.DOTALL)
    if not m_op:
        raise ValueError(f"Tanimlanamayan IR satiri: {line}")

    opname = m_op.group(1)
    is_vol = bool(m_op.group(2))
    irtype = m_op.group(3)
    operands = split_top_level_args(m_op.group(4))
    return {
        "op": opname,
        "volatile": is_vol,
        "type": irtype,
        "dst": dst,
        "args": operands,
    }


# ------------------------------------------------------------------
# Roca IR -> Freestanding C11 Lowering
# ------------------------------------------------------------------

def c_ident(name: str) -> str:
    return re.sub(r'[^A-Za-z0-9_]', '_', name)


def escape_c_str(raw_ir_str: str) -> str:
    # raw_ir_str includes surrounding quotes "..."
    inner = raw_ir_str[1:-1]
    out = ['"']
    for ch in inner:
        o = ord(ch)
        if ch == '"':
            out.append('\\"')
        elif ch == "\\":
            out.append("\\\\")
        elif ch == "\n":
            out.append("\\n")
        elif ch == "\r":
            out.append("\\r")
        elif ch == "\t":
            out.append("\\t")
        elif o < 32 or o >= 127:
            for b in ch.encode("utf-8"):
                out.append(f"\\x{b:02x}")
        else:
            out.append(ch)
    out.append('"')
    return "".join(out)


def norm_c_expr(ir_type: str, expr: str) -> str:
    if ir_type in ("i8", "i16", "i32", "i64"):
        ct = C_TYPE_MAP[ir_type]
        return f"(uint64_t)(int64_t)({ct})({expr})"
    if ir_type in ("u8", "u16", "u32", "u64"):
        ct = C_TYPE_MAP[ir_type]
        return f"(uint64_t)({ct})({expr})"
    if ir_type == "bool":
        return f"(({expr}) ? 1ULL : 0ULL)"
    if ir_type == "ptr":
        return f"(uint64_t)(uintptr_t)({expr})"
    return f"(uint64_t)({expr})"


def signed_c_expr(ir_type: str, expr: str) -> str:
    if ir_type == "i8":
        return f"(int64_t)(int8_t)({expr})"
    if ir_type == "i16":
        return f"(int64_t)(int16_t)({expr})"
    if ir_type == "i32":
        return f"(int64_t)(int32_t)({expr})"
    return f"(int64_t)({expr})"


def unsigned_c_expr(ir_type: str, expr: str) -> str:
    if ir_type == "u8":
        return f"(uint64_t)(uint8_t)({expr})"
    if ir_type == "u16":
        return f"(uint64_t)(uint16_t)({expr})"
    if ir_type == "u32":
        return f"(uint64_t)(uint32_t)({expr})"
    return f"(uint64_t)({expr})"


def lower_ir_to_c(globals_list, externs, funcs) -> str:
    global_map = {g["name"]: g for g in globals_list}
    extern_map = {e["name"]: e for e in externs}
    func_map = {f["name"]: f for f in funcs}

    lines = [
        "/* Generated by tools/mobile/roca_wlf_build.py from Roca IR */",
        "#include <stdint.h>",
        "#include <stddef.h>",
        "",
    ]

    # Globals as aligned byte storage so addr_of, gep, scalar load/store all unify cleanly.
    for g in globals_list:
        cname = "g_mem_" + c_ident(g["name"])
        sz = max(1, g["size"])
        al = max(8, g["align"]) if sz >= 8 else max(1, g["align"])
        init_bytes = [0] * sz
        if g["has_init"]:
            v = g["init_int"]
            n_init = min(sz, 8)
            raw_b = int(v).to_bytes(8, "little", signed=(v < 0))
            for i in range(n_init):
                init_bytes[i] = raw_b[i]
        init_list = ", ".join(str(b) for b in init_bytes)
        lines.append(f"static uint8_t {cname}[{sz}] __attribute__((aligned({al}), unused)) = {{ {init_list} }};")
    if globals_list:
        lines.append("")

    # Extern declarations
    for e in externs:
        ret_c = C_TYPE_MAP.get(e["ret_type"], "uint64_t")
        if e["params"] == 0:
            params_c = "void"
        else:
            params_c = ", ".join(f"uint64_t p{i}" for i in range(e["params"]))
        lines.append(f"extern {ret_c} {e['name']}({params_c});")
    if externs:
        lines.append("")

    # Forward declarations for all Roca functions
    for f in funcs:
        ret_c = C_TYPE_MAP.get(f["ret_type"], "uint64_t")
        if f["params"] == 0:
            params_c = "void"
        else:
            params_c = ", ".join(f"uint64_t p{i}" for i in range(f["params"]))
        linkage = "" if (f["is_export"] or f["name"] == "main") else "static "
        lines.append(f"{linkage}{ret_c} rf_{c_ident(f['name'])}({params_c});")
    lines.append("")

    # Lower each function body
    for f in funcs:
        ret_ir = f["ret_type"]
        ret_c = C_TYPE_MAP.get(ret_ir, "uint64_t")
        if f["params"] == 0:
            params_c = "void"
        else:
            params_c = ", ".join(f"uint64_t p{i}" for i in range(f["params"]))
        linkage = "" if (f["is_export"] or f["name"] == "main") else "static "
        lines.append(f"{linkage}{ret_c} rf_{c_ident(f['name'])}({params_c}) {{")

        # Collect referenced labels & analyze locals, temps, addr_of locals, and variable types
        referenced_labels = {
            ins["label"] for ins in f["instrs"] if ins["op"] in ("jmp", "jz", "jnz")
        }
        addr_locals = {}
        max_temp = -1
        max_loc = f["locals"] - 1
        var_types = {}

        def scan_op_idx(tok: str):
            nonlocal max_temp, max_loc
            if tok.startswith("v") and tok[1:].isdigit():
                max_temp = max(max_temp, int(tok[1:]))
            elif tok.startswith("loc") and tok[3:].isdigit():
                max_loc = max(max_loc, int(tok[3:]))

        for ins in f["instrs"]:
            op = ins["op"]
            if ins.get("dst"):
                scan_op_idx(ins["dst"])
            for k in ("cond", "addr", "val", "arg", "callee"):
                if ins.get(k):
                    scan_op_idx(ins[k])
            for a in ins.get("args", []):
                scan_op_idx(a)

            # Record addr_of locals
            if op == "addr_of" and len(ins["args"]) == 1:
                tgt = ins["args"][0]
                if tgt.startswith("loc") and tgt[3:].isdigit():
                    addr_locals[tgt] = max(addr_locals.get(tgt, 256), 512)

            # Track types from defining instructions
            dst = ins.get("dst")
            if dst:
                if op in ("cmp_eq", "cmp_ne", "cmp_lt", "cmp_le", "cmp_gt", "cmp_ge", "not"):
                    var_types[dst] = "bool"
                elif op in ("addr_of", "gep"):
                    var_types[dst] = "ptr"
                elif op in ("mov", "add", "sub", "mul", "div", "mod", "and", "or", "xor",
                            "shl", "shr", "neg", "bitnot", "load", "cast", "call", "call_indirect"):
                    var_types[dst] = ins["type"]

            # Also infer parameter types from typed arithmetic usages
            if op in ("add", "sub", "mul", "div", "mod", "mov", "shl", "shr"):
                for a in ins.get("args", []):
                    if a.startswith("loc") and a not in var_types:
                        var_types[a] = ins["type"]

        # Declare temps and locals
        for t in range(max_temp + 1):
            lines.append(f"    uint64_t v{t} __attribute__((unused)) = 0ULL;")
        for l in range(max(f["params"], max_loc + 1)):
            lname = f"loc{l}"
            if lname in addr_locals:
                bsz = addr_locals[lname]
                lines.append(f"    uint8_t {lname}_buf[{bsz}] __attribute__((aligned(16), unused)) = {{0}};")
                if l < f["params"]:
                    lines.append(f"    *(uint64_t *)(void *){lname}_buf = p{l};")
            else:
                init_expr = f"p{l}" if l < f["params"] else "0ULL"
                lines.append(f"    uint64_t {lname} __attribute__((unused)) = {init_expr};")

        def op_type(tok: str) -> str:
            if tok in var_types:
                return var_types[tok]
            if tok.startswith("@"):
                gn = tok[1:]
                if gn in global_map:
                    return global_map[gn]["type"]
                return "ptr"
            if tok.startswith('"'):
                return "ptr"
            return "i64"

        def read_expr(tok: str) -> str:
            if tok.startswith("v") and tok[1:].isdigit():
                return tok
            if tok.startswith("loc") and tok[3:].isdigit():
                if tok in addr_locals:
                    return f"(*(uint64_t *)(void *){tok}_buf)"
                return tok
            if tok.startswith("@"):
                gn = tok[1:]
                g = global_map[gn]
                ct = C_TYPE_MAP.get(g["type"], "uint64_t")
                cname = "g_mem_" + c_ident(gn)
                if g["type"] in SIGNED_TYPES:
                    return f"(uint64_t)(int64_t)(*(volatile {ct} *)(void *){cname})"
                if g["type"] == "ptr":
                    return f"(uint64_t)(uintptr_t)(*(volatile uintptr_t *)(void *){cname})"
                return f"(uint64_t)(*(volatile {ct} *)(void *){cname})"
            if tok.startswith('"'):
                return f"(uint64_t)(uintptr_t){escape_c_str(tok)}"
            if re.match(r'^-?\d+$', tok):
                iv = int(tok)
                if iv < 0:
                    return f"(uint64_t)(int64_t)({iv}LL)"
                return f"{iv}ULL"
            return tok

        def write_stmt(dst_tok: str, val_expr: str) -> str:
            if dst_tok in addr_locals:
                return f"    *(uint64_t *)(void *){dst_tok}_buf = ({val_expr});"
            return f"    {dst_tok} = ({val_expr});"

        def cmp_operands_signed(a_tok: str, b_tok: str) -> bool:
            ta = op_type(a_tok)
            tb = op_type(b_tok)
            is_imm_a = bool(re.match(r'^-?\d+$', a_tok))
            is_imm_b = bool(re.match(r'^-?\d+$', b_tok))
            if not is_imm_a and ta in UNSIGNED_TYPES:
                return False
            if not is_imm_b and tb in UNSIGNED_TYPES:
                return False
            return True

        # Emit instructions
        for ins in f["instrs"]:
            op = ins["op"]
            if op == "label":
                if ins["label"] in referenced_labels:
                    lines.append(f"{ins['label']}: ;")
            elif op == "nop":
                continue
            elif op == "jmp":
                lines.append(f"    goto {ins['label']};")
            elif op == "jz":
                lines.append(f"    if (({read_expr(ins['cond'])}) == 0ULL) goto {ins['label']};")
            elif op == "jnz":
                lines.append(f"    if (({read_expr(ins['cond'])}) != 0ULL) goto {ins['label']};")
            elif op == "ret":
                if ret_ir == "void" or ins["arg"] is None:
                    lines.append("    return;")
                else:
                    lines.append(f"    return ({ret_c})({read_expr(ins['arg'])});")
            elif op == "mov":
                e = norm_c_expr(ins["type"], read_expr(ins["args"][0]))
                lines.append(write_stmt(ins["dst"], e))
            elif op == "cast":
                e = norm_c_expr(ins["type"], read_expr(ins["args"][0]))
                lines.append(write_stmt(ins["dst"], e))
            elif op in ("add", "sub", "mul", "div", "mod", "and", "or", "xor", "shl", "shr"):
                t = ins["type"]
                a_e = read_expr(ins["args"][0])
                b_e = read_expr(ins["args"][1])
                sym_map = {
                    "add": "+", "sub": "-", "mul": "*", "div": "/", "mod": "%",
                    "and": "&", "or": "|", "xor": "^", "shl": "<<", "shr": ">>",
                }
                sym = sym_map[op]
                if op in ("div", "mod", "shr") and t in SIGNED_TYPES:
                    raw = f"({signed_c_expr(t, a_e)} {sym} {signed_c_expr(t, b_e)})"
                elif op in ("div", "mod", "shr"):
                    raw = f"({unsigned_c_expr(t, a_e)} {sym} {unsigned_c_expr(t, b_e)})"
                else:
                    raw = f"(({a_e}) {sym} ({b_e}))"
                lines.append(write_stmt(ins["dst"], norm_c_expr(t, raw)))
            elif op == "neg":
                t = ins["type"]
                a_e = read_expr(ins["args"][0])
                raw = f"(-{signed_c_expr(t, a_e)})"
                lines.append(write_stmt(ins["dst"], norm_c_expr(t, raw)))
            elif op == "not":
                a_e = read_expr(ins["args"][0])
                lines.append(write_stmt(ins["dst"], f"(({a_e}) == 0ULL ? 1ULL : 0ULL)"))
            elif op == "bitnot":
                t = ins["type"]
                a_e = read_expr(ins["args"][0])
                lines.append(write_stmt(ins["dst"], norm_c_expr(t, f"(~({a_e}))")))
            elif op in ("cmp_eq", "cmp_ne", "cmp_lt", "cmp_le", "cmp_gt", "cmp_ge"):
                a_tok, b_tok = ins["args"][0], ins["args"][1]
                a_e = read_expr(a_tok)
                b_e = read_expr(b_tok)
                csym = {
                    "cmp_eq": "==", "cmp_ne": "!=",
                    "cmp_lt": "<", "cmp_le": "<=",
                    "cmp_gt": ">", "cmp_ge": ">=",
                }[op]
                if op in ("cmp_lt", "cmp_le", "cmp_gt", "cmp_ge") and cmp_operands_signed(a_tok, b_tok):
                    expr = f"((({signed_c_expr('i64', a_e)}) {csym} ({signed_c_expr('i64', b_e)})) ? 1ULL : 0ULL)"
                else:
                    expr = f"((({a_e}) {csym} ({b_e})) ? 1ULL : 0ULL)"
                lines.append(write_stmt(ins["dst"], expr))
            elif op == "addr_of":
                tgt = ins["args"][0]
                if tgt in addr_locals:
                    expr = f"(uint64_t)(uintptr_t){tgt}_buf"
                elif tgt.startswith("@"):
                    nm = tgt[1:]
                    if nm in global_map:
                        expr = f"(uint64_t)(uintptr_t)g_mem_{c_ident(nm)}"
                    elif nm in func_map:
                        expr = f"(uint64_t)(uintptr_t)&rf_{c_ident(nm)}"
                    elif nm in extern_map:
                        expr = f"(uint64_t)(uintptr_t)&{nm}"
                    else:
                        raise ValueError(f"Bilinmeyen addr_of hedefi: {tgt}")
                else:
                    raise ValueError(f"Beklenmeyen addr_of hedefi: {tgt}")
                lines.append(write_stmt(ins["dst"], expr))
            elif op == "gep":
                base_e = read_expr(ins["args"][0])
                off_e = read_expr(ins["args"][1])
                expr = f"(uint64_t)((uintptr_t)({base_e}) + (uintptr_t)({off_e}))"
                lines.append(write_stmt(ins["dst"], expr))
            elif op == "load":
                t = ins["type"]
                ct = C_TYPE_MAP[t]
                vol = "volatile " if ins["volatile"] else ""
                addr_e = read_expr(ins["args"][0])
                deref = f"(*({vol}{ct} *)(uintptr_t)({addr_e}))"
                lines.append(write_stmt(ins["dst"], norm_c_expr(t, deref)))
            elif op == "store":
                t = ins["type"]
                ct = C_TYPE_MAP[t]
                vol = "volatile " if ins["volatile"] else ""
                addr_e = read_expr(ins["addr"])
                val_e = read_expr(ins["val"])
                lines.append(f"    *({vol}{ct} *)(uintptr_t)({addr_e}) = ({ct})({val_e});")
            elif op == "call":
                callee = ins["callee"]
                c_fn = callee if callee in extern_map else f"rf_{c_ident(callee)}"
                c_args = ", ".join(f"(uint64_t)({read_expr(a)})" for a in ins["args"])
                call_expr = f"{c_fn}({c_args})"
                if ins["dst"] and ins["type"] != "void":
                    lines.append(write_stmt(ins["dst"], norm_c_expr(ins["type"], call_expr)))
                else:
                    lines.append(f"    {call_expr};")
            elif op == "call_indirect":
                fn_e = read_expr(ins["callee"])
                ret_ic = C_TYPE_MAP.get(ins["type"], "uint64_t")
                n_args = len(ins["args"])
                param_sig = "void" if n_args == 0 else ", ".join(["uint64_t"] * n_args)
                c_args = ", ".join(f"(uint64_t)({read_expr(a)})" for a in ins["args"])
                call_expr = f"(({ret_ic} (*)({param_sig}))(uintptr_t)({fn_e}))({c_args})"
                if ins["dst"] and ins["type"] != "void":
                    lines.append(write_stmt(ins["dst"], norm_c_expr(ins["type"], call_expr)))
                else:
                    lines.append(f"    {call_expr};")
            elif op == "asm":
                lines.append(f"    /* {ins['raw']} */")
            else:
                raise ValueError(f"Desteklenmeyen IR komutu: {op}")

        if ret_ir != "void" and (not f["instrs"] or f["instrs"][-1]["op"] != "ret"):
            lines.append(f"    return ({ret_c})0;")
        lines.append("}")
        lines.append("")

    return "\n".join(lines)


# ------------------------------------------------------------------
# Metadata Extraction & Cross-Compilation & Packing
# ------------------------------------------------------------------

def extract_app_meta(rca_path: str, funcs):
    stem = os.path.splitext(os.path.basename(rca_path))[0]
    meta = {
        "name": re.sub(r"[^a-zA-Z0-9_-]", "_", stem)[:31],
        "title": stem,
        "version": "1.0",
        "publisher": "Arctian Mobile (Roca)",
        "category": "Mobile",
        "role": "ui",
        "w": 480,
        "h": 800,
        "resizable": False,
        "system": False,
        "permissions": ["fs"],
    }
    for f in funcs:
        if f["name"] == "mobile_app_info":
            strs = []
            u32s = []
            for ins in f["instrs"]:
                if ins["op"] == "store":
                    val = ins["val"]
                    if val.startswith('"') and val.endswith('"'):
                        strs.append(val[1:-1])
                    elif val.isdigit():
                        u32s.append(int(val))
            if len(strs) >= 1 and strs[0]:
                meta["name"] = re.sub(r"[^a-zA-Z0-9_-]", "_", strs[0])[:31]
            if len(strs) >= 2 and strs[1]:
                meta["title"] = strs[1][:63]
            if len(strs) >= 3 and strs[2]:
                meta["version"] = strs[2][:15]
            if len(u32s) >= 2 and u32s[0] > 0 and u32s[1] > 0:
                meta["w"] = u32s[0]
                meta["h"] = u32s[1]
            break
    return meta


def build_aarch64_elf(c_app_path: str, shim_path: str, out_elf_path: str):
    gcc = shutil.which("aarch64-linux-gnu-gcc")
    use_wsl = False
    if not gcc:
        wsl = shutil.which("wsl")
        if wsl:
            chk = subprocess.run(["wsl", "which", "aarch64-linux-gnu-gcc"],
                                 capture_output=True, text=True)
            if chk.returncode == 0 and chk.stdout.strip():
                use_wsl = True
                gcc = chk.stdout.strip()
    if not gcc:
        raise SystemExit("HATA: aarch64-linux-gnu-gcc bulunamadi (yerel PATH veya WSL icinde)")

    cflags = [
        "-O2", "-std=c11", "-static", "-nostdlib", "-ffreestanding",
        "-fno-builtin", "-fno-stack-protector", "-fno-asynchronous-unwind-tables",
        "-mgeneral-regs-only",
        "-Wall", "-Wextra", "-Werror",
        "-Wl,-Ttext-segment=0x40000000",
        "-Wl,-z,max-page-size=4096",
        "-Wl,--build-id=none",
        "-s",
    ]

    if use_wsl:
        cmd = [
            "wsl", gcc, *cflags,
            win_to_wsl_path(c_app_path),
            win_to_wsl_path(shim_path),
            "-o", win_to_wsl_path(out_elf_path),
        ]
    else:
        cmd = [gcc, *cflags, c_app_path, shim_path, "-o", out_elf_path]

    res = subprocess.run(cmd, capture_output=True, text=True)
    if res.returncode != 0:
        raise SystemExit(
            f"HATA: aarch64-linux-gnu-gcc derlemesi basarisiz (RC={res.returncode}):\n"
            f"{res.stdout}\n{res.stderr}"
        )


def main() -> int:
    ap = argparse.ArgumentParser(
        description="Roca (.rca) -> ARM64 Ring-3 ELF64 -> Arctian Mobile (.wlf) derleyici koprusu"
    )
    ap.add_argument("input", help="Girdi Roca dosyasi (.rca)")
    ap.add_argument("-o", "--out", help="Cikti .wlf yolu (varsayilan: build/mobile/apps/<app>-aarch64.wlf)")
    ap.add_argument("--roca", default="", help="roca.exe yolu")
    ap.add_argument("--emit-c", default="", help="Uretilen ara C kodunu kaydet")
    ap.add_argument("--keep-temp", action="store_true", help="Gecici .o/.c/.elf dosyalarini silme")
    args = ap.parse_args()

    repo_root = find_repo_root()
    roca_exe = find_roca_exe(args.roca)
    in_abs = os.path.abspath(args.input)
    if not os.path.isfile(in_abs):
        raise SystemExit(f"HATA: Girdi dosyasi bulunamadi: {in_abs}")

    try:
        in_rel = os.path.relpath(in_abs, repo_root).replace("\\", "/")
    except ValueError:
        in_rel = in_abs

    # Step 1: Roca syntax & semantic check
    print(f"[1/5] Roca check: {in_rel}")
    chk = subprocess.run([roca_exe, "check", in_rel], cwd=repo_root, capture_output=True, text=True)
    if chk.returncode != 0:
        sys.stderr.write(chk.stdout + chk.stderr)
        return chk.returncode
    if chk.stdout.strip():
        print(f"      {chk.stdout.strip()}")

    # Step 2: Emit optimized Roca IR
    tmp_dir = tempfile.mkdtemp(prefix="roca_wlf_")
    try:
        tmp_obj = os.path.join(tmp_dir, "roca_tmp.o")
        print(f"[2/5] Roca IR uretiliyor (--freestanding --emit-ir)...")
        bld = subprocess.run(
            [roca_exe, "build", in_rel, "--freestanding", "--emit-ir", "-c", "-o", tmp_obj],
            cwd=repo_root,
            capture_output=True,
            text=True,
        )
        if bld.returncode != 0:
            sys.stderr.write(bld.stdout + bld.stderr)
            return bld.returncode

        ir_text = bld.stdout
        globals_list, externs, funcs = parse_ir_module(ir_text)
        print(f"      IR cozuldu: {len(globals_list)} global, {len(externs)} extern, {len(funcs)} fn")

        # Step 3: Lower Roca IR -> C11
        print("[3/5] Roca IR -> Freestanding C11 indirgeniyor...")
        c_code = lower_ir_to_c(globals_list, externs, funcs)
        c_path = os.path.join(tmp_dir, "roca_app.c")
        with open(c_path, "w", encoding="utf-8", newline="\n") as f:
            f.write(c_code)
        if args.emit_c:
            emit_c_abs = os.path.abspath(args.emit_c)
            os.makedirs(os.path.dirname(emit_c_abs), exist_ok=True)
            with open(emit_c_abs, "w", encoding="utf-8", newline="\n") as f:
                f.write(c_code)
            print(f"      Ara C kaydedildi: {emit_c_abs}")

        # Step 4: Cross-compile to AArch64 EL0 ELF64
        shim_path = os.path.join(repo_root, "tools", "mobile", "mobile_roca_shim.c")
        if not os.path.isfile(shim_path):
            raise SystemExit(f"HATA: Shim bulunamadi: {shim_path}")
        elf_path = os.path.join(tmp_dir, "app-aarch64.elf")
        print("[4/5] ARM64 EL0 ELF64 derleniyor (aarch64-linux-gnu-gcc)...")
        build_aarch64_elf(c_path, shim_path, elf_path)

        with open(elf_path, "rb") as f:
            elf_bytes = f.read()
        if len(elf_bytes) < 64 or elf_bytes[:4] != b"\x7fELF" or elf_bytes[4] != 2:
            raise SystemExit("HATA: Gecersiz ELF64 ciktisi")
        e_machine = struct.unpack_from("<H", elf_bytes, 18)[0]
        if e_machine != 183:
            raise SystemExit(f"HATA: Beklenen e_machine=183 (AArch64), alinan={e_machine}")

        # Step 5: Pack into signed ARM64 .wlf
        sys.path.insert(0, os.path.join(repo_root, "store", "common"))
        import wlflib  # type: ignore

        meta = extract_app_meta(in_abs, funcs)
        key_path = os.path.join(repo_root, "tools", "keys", "dev_rsa2048.txt")
        key = wlflib.load_key(key_path) if os.path.isfile(key_path) else None
        blob = wlflib.pack_ring3_elf(
            meta,
            elf_bytes,
            icon=DEFAULT_MOBILE_ICON_SVG,
            key=key,
            sign_pkg=(key is not None),
        )

        info = wlflib.validate(blob)
        sig_ok = wlflib.verify_pkg(blob, key) if key is not None else False
        assert info["arch"] == "aarch64", f"Beklenmeyen mimari: {info['arch']}"
        assert info["flags"] & wlflib.WLF_FLAG_RING3_ELF, "WLF_FLAG_RING3_ELF eksik"

        app_stem = meta["name"]
        out_path = os.path.abspath(
            args.out if args.out else os.path.join(repo_root, "build", "mobile", "apps", f"{app_stem}-aarch64.wlf")
        )
        os.makedirs(os.path.dirname(out_path), exist_ok=True)
        with open(out_path, "wb") as f:
            f.write(blob)

        out_rel = os.path.relpath(out_path, repo_root).replace("\\", "/")
        print(f"[5/5] ARM64 .WLF hazir: {out_rel}")
        print(
            f"      id={info['id']} title={info['title']!r} arch={info['arch']} "
            f"elf={len(elf_bytes)}B wlf={len(blob)}B signed={sig_ok} "
            f"awlf_marker={'AWLF' if b'AWLF' in elf_bytes else 'none'}"
        )
        return 0
    finally:
        if args.keep_temp:
            print(f"      Gecici dizin korundu: {tmp_dir}")
        else:
            shutil.rmtree(tmp_dir, ignore_errors=True)


if __name__ == "__main__":
    raise SystemExit(main())
