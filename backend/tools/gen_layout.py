#!/usr/bin/env python3
"""Turns include/sotto.h into include/sotto.wasm32.json, the description of the C interface that the JavaScript binding reads.

The file holds the offset of every struct field in the wasm32 build, the values of all enums and constants, and the types of all functions.

It also writes the number SOTTO_LAYOUT into sotto.h, which changes with every struct, value and function.

gen_layout.py            writes both
gen_layout.py --check    fails if the file is out of date, and lets a C compiler (CC, default clang) verify every number in it
"""
import json, os, re, subprocess, sys, zlib

here = os.path.dirname(os.path.abspath(__file__))
header, table = (os.path.join(here, "../include", name) for name in ("sotto.h", "sotto.wasm32.json"))
BASIC = {"uint8_t": ("u8", 1), "int32_t": ("i32", 4), "uint32_t": ("u32", 4), "int64_t": ("i64", 8), "uint64_t": ("u64", 8), "size_t": ("u32", 4),
         "float": ("f32", 4), "double": ("f64", 8), "char": ("i8", 1), "void": ("void", 0)}


def value(text, known):  # a constant expression: 12, 1u, 1 << 3, -2, or the name of an earlier constant
    text = re.sub(r"\b(\d+)[uUlL]+\b", r"\1", text.strip()).replace("UINT32_MAX", str(2**32 - 1))
    text = re.sub(r"\bSOTTO_\w+", lambda m: str(known[m[0]]), text)
    if not re.fullmatch(r"[-+*()<>|\s\da-fx]+", text): raise SystemExit("gen_layout.py: cannot read the number " + text)
    return int(eval(text, {"__builtins__": {}}))


def read():
    source = open(header, encoding="utf-8").read()
    text = re.sub(r"//[^\n]*|/\*.*?\*/", "", source, flags=re.S)
    values, structs, calls, types = {}, {}, {}, dict(BASIC)
    # One pass in the order of the header, because later declarations use earlier ones.
    for m in re.finditer(r"^#define (SOTTO_\w+)[ \t]+([^\n]+)|typedef enum (\w+) \{(.*?)\} \w+;|typedef struct (\w+) \{(.*?)\} \w+;|typedef (\w+) (sotto_\w+);"
                         r"|^SOTTO_API ([^;]+?)\(([^;]*)\);", text, re.S | re.M):
        define, number, enum, members, struct, fields, old, new, call, arguments = m.groups()
        if define and define != "SOTTO_API": values[define] = value(number, values)
        elif enum:
            at = -1
            for part in filter(str.strip, members.split(",")):
                name, _, number = part.partition("=")
                at = value(number, values) if number else at + 1
                values[name.strip()] = at
            types[enum] = types["uint32_t"]
        elif new: types[new] = types[old]
        elif struct:
            size, align, out = 0, 1, {}
            for field in filter(str.strip, fields.split(";")):
                for name, kind, bytes_, edge, count in names_of(field, types, structs, values):
                    size = -(-size // edge) * edge
                    out[name] = [kind, size] + ([count] if count > 1 else [])
                    size, align = size + bytes_ * count, max(align, edge)
            structs[struct] = {"size": -(-size // align) * align, "align": align, "fields": out}
        elif call:
            name = re.search(r"\w+$", call)[0]
            kinds = [] if arguments.strip() == "void" else [type_of(a) for a in re.sub(r"\s+", " ", arguments).split(",")]
            calls[name] = {"gives": type_of(call), "takes": [type_name(k, types) for k in kinds]}
            calls[name]["gives"] = type_name(calls[name]["gives"], types)
    return {"about": "Made by tools/gen_layout.py from sotto.h, for wasm32. fields: type, offset, and how many if it is an array",
            "values": values, "structs": structs, "calls": calls}


def number_of(made):  # the number for SOTTO_LAYOUT
    all_ = {**made, "values": {k: v for k, v in made["values"].items() if k != "SOTTO_LAYOUT"}}
    return zlib.crc32(json.dumps(all_, sort_keys=True).encode())


def type_of(declaration):  # "const char *name" -> "char*"; an array argument counts as a pointer
    words = re.sub(r"\bconst\b", "", declaration)
    return re.search(r"\w+", words)[0] + "*" * (words.count("*") + words.count("["))


def type_name(c, types):
    if c.endswith("**"): return "pointer"
    if c == "char*": return "text"
    if c.endswith("*"): return "pointer"
    return types[c][0] if c in types else "pointer" # a callback type


def names_of(field, types, structs, values):  # (name, type, size, alignment, count) of each name in one declaration
    function = re.search(r"\(\*(\w+)\)", field)
    if function: return [(function[1], "function", 4, 4, 1)]
    base, rest = re.match(r"\s*(?:const\s+)?(\w+)(.*)", field, re.S).groups()
    found = []
    for one in rest.split(","):
        name = re.search(r"(\w+)\s*((?:\[[^\]]*\]\s*)*)$", re.sub(r"\bconst\b", "", one).strip())
        count = 1
        for length in re.findall(r"\[([^\]]*)\]", name[2]): count *= value(length, values)
        stars = re.sub(r"\[[^\]]*\]", "", one).count("*") # but not the * in [SIDE * SIDE]
        if stars or (base not in types and base not in structs): found.append((name[1], type_name(base + "*" * max(stars, 1), types), 4, 4, count))
        elif base in structs: found.append((name[1], base, structs[base]["size"], structs[base]["align"], count))
        else: found.append((name[1], types[base][0], types[base][1], types[base][1], count))
    return found


def check(made):
    lines = ['#include <stddef.h>', '#include "%s"' % os.path.abspath(header), "#define IS(a, b) _Static_assert((long long)(a) == (b), #a)"]
    lines += ["IS(%s, %dll);" % v for v in made["values"].items()]
    for name, s in made["structs"].items():
        lines += ["IS(sizeof(%s), %d);" % (name, s["size"])]
        lines += ["IS(offsetof(%s, %s), %d);" % (name, f, v[1]) for f, v in s["fields"].items()]
        ends = [v[1] for v in s["fields"].values()][1:] + [s["size"]]
        sizes = {"u8": 1, "i8": 1, "i64": 8, "u64": 8, "f64": 8, **{n: t["size"] for n, t in made["structs"].items()}}
        lines += ["IS(sizeof(((%s *)0)->%s), %d);" % (name, f, sizes.get(v[0], 4) * (v[2] if len(v) > 2 else 1)) for f, v in s["fields"].items()]
    compiler = os.environ.get("CC", "clang").split()
    done = subprocess.run(compiler + ["--target=wasm32", "-ffreestanding", "-fsyntax-only", "-x", "c", "-"], input="\n".join(lines), text=True)
    if done.returncode: raise SystemExit("gen_layout.py: a number is wrong")
    if made["values"]["SOTTO_LAYOUT"] != number_of(made): raise SystemExit("gen_layout.py: SOTTO_LAYOUT is old: run tools/gen_layout.py")
    if not os.path.exists(table) or json.load(open(table, encoding="utf-8")) != made: raise SystemExit("gen_layout.py: sotto.wasm32.json is old: run tools/gen_layout.py")
    print("layout: %d structs, %d values, %d calls, %d checks, 0 failures" % (len(made["structs"]), len(made["values"]), len(made["calls"]), len(lines) - 3))


if __name__ == "__main__":
    result = read()
    if "--check" in sys.argv: check(result)
    else:
        source, number = open(header, encoding="utf-8").read(), number_of(result)
        result["values"]["SOTTO_LAYOUT"] = number
        with open(header, "w", encoding="utf-8") as f: f.write(re.sub(r"(#define SOTTO_LAYOUT) \d+u", r"\1 %du" % number, source))
        with open(table, "w", encoding="utf-8") as f:
            f.write("{\n" + ",\n".join('"%s": %s' % (k, json.dumps(v) if isinstance(v, str) else "{\n" + ",\n".join("  %s: %s" % (json.dumps(n), json.dumps(x)) for n, x in v.items()) + "\n}")
                                        for k, v in result.items()) + "\n}\n")
