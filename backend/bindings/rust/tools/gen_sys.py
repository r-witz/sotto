#!/usr/bin/env python3
"""Generates src/sys.rs, with every constant, struct and function of include/sotto.h.

usage: gen_sys.py [--check]      --check only tells whether src/sys.rs is up to date
"""
import os, re, sys

here = os.path.dirname(os.path.abspath(__file__))
header, out = os.path.join(here, "../../../include/sotto.h"), os.path.join(here, "../src/sys.rs")
TYPES = {"uint8_t": "u8", "int32_t": "i32", "uint32_t": "u32", "int64_t": "i64", "uint64_t": "u64", "size_t": "usize", "float": "f32", "double": "f64", "char": "c_char", "void": "c_void"}
SIGNED = ("sotto_problem", "sotto_event_type", "sotto_answer")  # the header stores these enums as int32_t, all others as uint32_t


def number(text, known):
    text = re.sub(r"\b(\d+)[uU]\b", r"\1", text.strip()).replace("UINT32_MAX", str(2**32 - 1))
    text = re.sub(r"\bSOTTO_\w+", lambda m: str(known[m[0]]), text)
    if not re.fullmatch(r"[-+*()<>|\s\d]+", text): raise SystemExit("gen_sys.py: cannot read the number " + text)
    return int(eval(text, {"__builtins__": {}}))


def typed(words, stars):  # words: a C type with const and *; stars: how many * to add, because an array argument is a pointer
    base = next(w for w in re.findall(r"\w+", words) if w != "const")
    parts, made = words.split("*"), TYPES.get(base, base)
    for part in parts[:-1] + [parts[0]] * stars: made = ("*const " if "const" in part.split() else "*mut ") + made
    return made


def declared(text, values, argument):  # "const char *name" -> [(name, Rust type)], with one pair for each declared name
    text = re.sub(r"\s+", " ", text.strip())
    function = re.fullmatch(r"(.*?)\(\*(\w+)\)\((.*)\)", text)
    if function: return [(function[2], "Option<%s>" % pointer(function[1], function[3], values))]
    head, *more = text.split(",") if not argument else [text]
    m = re.fullmatch(r"(.*?)(\w+)((?:\[[^\]]*\])*)", head.strip())
    base, found = re.match(r"((?:const )?\w+)", m[1])[1], []
    for one in [head] + [base + " " + x for x in more]:
        words, name, sizes = re.fullmatch(r"(.*?)(\w+)\s*((?:\[[^\]]*\]\s*)*)", one.strip()).groups()
        kind = typed(words, 1 if sizes and argument else 0)
        if sizes and not argument: kind = "[%s; %d]" % (kind, number(sizes.strip("[]"), values))
        found.append((name, kind))
    return found


def takes(text, values):
    return ", ".join("%s: %s" % ({"type": "r#type"}.get(n, n), k) for a in text.split(",") if a.strip() != "void" for n, k in declared(a, values, True))


def gives(text):
    kind = typed(text, 0)
    return "" if kind == "c_void" else " -> " + kind


def pointer(result, arguments, values): return 'unsafe extern "C" fn(%s)%s' % (takes(arguments, values), gives(result))


def made():
    text = re.sub(r"//[^\n]*|/\*.*?\*/", "", open(header, encoding="utf-8").read(), flags=re.S)
    values, lines, calls = {}, [], []
    def constant(name, value, kind): values[name] = value; lines.append("pub const %s: %s = %d;" % (name, kind, value))
    for m in re.finditer(r"^#define (SOTTO_\w+)[ \t]+([^\n]+)|(?:typedef )?enum (\w*) ?\{(.*?)\}|typedef struct (\w+) \{(.*?)\n?\} \w+;|typedef struct (\w+) \w+;|typedef (\w+) (sotto_\w+);"
                         r"|typedef void \(\*(\w+)\)\((.*?)\);|^SOTTO_API ([^;(]+?)(\w+)\(([^;]*)\);", text, re.S | re.M):
        define, value, enum, members, struct, fields, opaque, old, new, callback, given, result, call, arguments = m.groups()
        if define and define != "SOTTO_API": constant(define, number(value, values), "u32")
        elif members:
            at = -1
            for part in filter(str.strip, members.split(",")):
                name, _, value = part.partition("=")
                at = number(value, values) if value else at + 1
                constant(name.strip(), at, "i32" if enum in SIGNED else "u32")
        elif struct:
            all_ = [p for f in filter(str.strip, fields.split(";")) for p in declared(f, values, False)]
            lines.append("#[repr(C)]\n#[derive(Clone, Copy)]\npub struct %s {\n%s}" % (struct, "".join("    pub %s: %s,\n" % ({"type": "r#type"}.get(n, n), k) for n, k in all_)))
        elif opaque: lines.append("#[repr(C)]\npub struct %s {\n    _private: [u8; 0],\n    _pinned: core::marker::PhantomData<(*mut u8, core::marker::PhantomPinned)>,\n}" % opaque)
        elif new: lines.append("pub type %s = %s;" % (new, TYPES[old]))
        elif callback: lines.append("pub type %s = %s;" % (callback, pointer("void ", given, values)))
        elif call: calls.append("    pub fn %s(%s)%s;" % (call, takes(arguments, values), gives(result)))
    return "\n".join(["//! `sotto.h` as it is, made by tools/gen_sys.py. What everything means is written there; everything here is unsafe to call.",
                      "#![allow(non_camel_case_types, missing_docs)]", "use core::ffi::{c_char, c_void};", ""] + lines + ["", 'unsafe extern "C" {'] + calls + ["}", ""])


text = made()
if "--check" not in sys.argv: open(out, "w", encoding="utf-8").write(text)
elif open(out, encoding="utf-8").read() != text: raise SystemExit("src/sys.rs is old: run tools/gen_sys.py")
