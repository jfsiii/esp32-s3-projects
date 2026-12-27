"""Turns the LLVM code that Blood writes with --emit-ir into C, so that the chip's own compiler (GCC) can build it.

It covers what the liquid uses, stops at anything it doesn't know, and takes only what the exported functions reach.
Compile the result with -fwrapv -fno-strict-aliasing.
"""
import re
import struct
import sys

NAME = r'[%@](?:"[^"]*"|[\w.$-]+)'
BITS = {"i1": 1, "i8": 8, "i16": 16, "i32": 32, "i64": 64}
PRELUDE = """// Made by to_c.py from Blood's LLVM code. Changes are lost at the next build.
#include <stdint.h>
#include <stddef.h>
#if defined(__XTENSA__)
#define PER_THREAD  // runtime.c has one for all
// Keeps the code in memory. From flash it competes with everything else for the 16 KB that each core can keep at hand.
#define FAST __attribute__((section(".iram1.liquid")))
// These instructions stop at the largest and smallest value by themselves. Only what isn't a number needs a test.
static inline __attribute__((always_inline)) uint32_t to_int(float v) {
  int32_t whole;
  __asm__("trunc.s %0, %1, 0" : "=a"(whole) : "f"(v));
  return v == v ? (uint32_t) whole : 0;
}
#else
#define PER_THREAD _Thread_local
#define FAST
static inline uint32_t to_int(float v) {
  return v != v ? 0 : v <= -2147483648.0f ? 0x80000000u : v >= 2147483648.0f ? 0x7fffffffu : (uint32_t) (int32_t) v;
}
#endif
static inline uint32_t to_uint(float v) {
  return !(v > 0) ? 0 : v >= 4294967296.0f ? 0xffffffffu : (uint32_t) v;
}
"""


class Unknown(Exception):
    pass


def split(text):
    """Splits at the commas that aren't inside brackets."""
    parts, depth, start = [], 0, 0
    for at, char in enumerate(text):
        depth += (char in "([{<") - (char in ")]}>")
        if char == "," and depth == 0:
            parts.append(text[start:at].strip())
            start = at + 1
    return parts + [text[start:].strip()] if text.strip() else []


def closing(text, start):
    """Where the bracket that opens at `start` closes."""
    depth = 0
    for at in range(start, len(text)):
        depth += (text[at] in "([{") - (text[at] in ")]}")
        if depth == 0:
            return at
    raise Unknown(text)


def take_type(text):
    """The type that `text` starts with, and the rest."""
    text = text.strip()
    if text[0] in "{[":
        end = closing(text, 0) + 1
        return text[:end], text[end:].strip()
    if not (found := re.match(r"%[\w.]+|i\d+\b|float\b|double\b|ptr\b|void\b", text)):
        raise Unknown(f"type: {text}")
    return found.group(), text[found.end():].strip()


def take_argument(text):
    """Type and value of an argument, without its attributes."""
    kind, rest = take_type(text)
    rest = re.sub(r"\b(?:sret|byval)\([^)]*\)|\bdereferenceable(?:_or_null)?\(\d+\)|\balign \d+|"
                  r"\b(?:noundef|nonnull|noalias|nocapture|readonly|readnone|writeonly|immarg|returned|signext|zeroext|inreg)\b",
                  "", rest)
    return kind, rest.strip()


def identifier(name):
    return re.sub(r"\W", "_", name[1:].strip('"'))


class Translator:
    def __init__(self, files):
        self.structs, self.globals, self.functions, self.declared = {}, {}, {}, {}
        for text in files:
            self.read(text)
        self.kinds, self.kind_text = {}, []
        self.wanted, self.seen = [], set()

    def read(self, text):
        lines = iter(text.splitlines())
        for line in lines:
            if found := re.match(r"(%[\w.]+) = type (.*)", line):
                self.structs[found[1]] = found[2]
            elif found := re.match(rf"({NAME}) = (.*)", line):
                self.keep(self.globals, found[1], found[2], bool(re.search(r"\bexternal\b", found[2])))
            elif line.startswith("declare "):
                self.declared[re.search(rf"({NAME})\(", line)[1]] = line
            elif line.startswith("define "):
                body = []
                while (inner := next(lines)) != "}":
                    if inner.strip().startswith("switch"):
                        while not inner.rstrip().split(", !")[0].endswith("]"):
                            inner += " " + next(lines).strip()
                    body.append(inner)
                self.keep(self.functions, re.search(rf"({NAME})\(", line)[1], (line, body), False)

    @staticmethod
    def keep(where, name, what, outside):
        """Files hold copies of each other's functions and tables, to be used for inlining. The original wins."""
        head = what if isinstance(what, str) else what[0]
        rank = 0 if outside else 1 if "available_externally" in head else 2
        if name not in where or rank > where[name][0]:
            where[name] = (rank, what)
        elif rank == 2 == where[name][0] and where[name][1] != what:
            where[name] = (rank, None)  # an error only if something uses it

    def c_type(self, kind):
        if kind in BITS:
            return "_Bool" if kind == "i1" else f"uint{BITS[kind]}_t"
        if kind in ("float", "double", "void"):
            return kind
        if kind == "ptr":
            return "char *"
        if kind not in self.kinds:
            if found := re.fullmatch(r"\[(\d+) x (.*)\]", kind):
                inside = f"{self.c_type(found[2])} at[{found[1]}];"
            else:
                members = split((self.structs[kind] if kind[0] == "%" else kind).strip()[1:-1])
                inside = " ".join(f"{self.c_type(member)} m{i};" for i, member in enumerate(members))
            self.kinds[kind] = name = f"T{len(self.kinds)}"
            self.kind_text.append(f"typedef struct {{ {inside} }} {name};  // {kind[:90]}")
        return self.kinds[kind]

    def member(self, kind, index):
        """How to reach a part of a value in C, and that part's type."""
        if found := re.fullmatch(r"\[(\d+) x (.*)\]", kind):
            return f".at[{index}]", found[2]
        return f".m{int(index)}", split((self.structs[kind] if kind[0] == "%" else kind).strip()[1:-1])[int(index)]

    def layout(self, kind):
        """Size and alignment on the board."""
        if kind == "ptr" or kind in ("float", "double"):
            return (8, 8) if kind == "double" else (4, 4)
        if kind in BITS:
            return ((BITS[kind] + 7) // 8,) * 2
        if found := re.fullmatch(r"\[(\d+) x (.*)\]", kind):
            size, align = self.layout(found[2])
            return size * int(found[1]), align
        end, most = 0, 1
        for member in split((self.structs[kind] if kind[0] == "%" else kind).strip()[1:-1]):
            size, align = self.layout(member)
            end, most = -(-end // align) * align + size, max(most, align)
        return -(-end // most) * most, most

    def want(self, name):
        if name not in self.seen:
            self.seen.add(name)
            self.wanted.append(name)
        return identifier(name)

    def value(self, kind, text):
        if text[0] == "%":
            return "v_" + identifier(text)
        if text[0] == "@":
            return f"((char *) {'' if self.is_function(text) else '&'}{self.want(text)})"
        if text in ("poison", "undef", "zeroinitializer"):
            return f"(({self.c_type(kind)}) {{0}})" if kind[0] in "%{[" else "0"
        if text in ("true", "false", "null"):
            return {"true": "1", "false": "0", "null": "((char *) 0)"}[text]
        if kind in ("float", "double"):
            number = struct.unpack(">d", bytes.fromhex(text[2:].zfill(16)))[0] if text.startswith("0x") else float(text)
            if number != number or abs(number) == float("inf"):
                raise Unknown(f"number: {text}")
            return f"({number.hex()}{'f' if kind == 'float' else ''})"
        if kind in BITS and re.fullmatch(r"-?\d+", text):
            number = int(text) & ((1 << BITS[kind]) - 1)
            return f"{number}ull" if kind == "i64" else f"{number}u"
        if found := re.fullmatch(r"inttoptr \((i\d+) (\d+) to ptr\)", text):
            return f"((char *) (uintptr_t) {found[2]}u)"
        if kind == "i32" and text.startswith("trunc (i64 sub (i64 ptrtoint (ptr @.fn_"):
            return "0u"  # where a failed check is, in code for the Mac; 32-bit code has a number there
        raise Unknown(f"value: {kind} {text}")

    def is_function(self, name):
        return name in self.functions or name in self.declared

    def signature(self, line, name):
        """The C head of a function, and its arguments' names."""
        before, after = line.split(f"{name}(", 1)
        inside = after[:closing("(" + after, 0) - 1]
        rest = after[len(inside) + 1:]
        result = re.search(r"(\{[^{}]*\}|\[[^\[\]]*\]|%[\w.]+|i\d+|float|double|ptr|void)\s*$", before)[1]
        arguments = []
        for part in split(inside):
            if part == "...":
                raise Unknown(f"variable arguments: {name}")
            kind, value = take_argument(part)
            only = " restrict" if kind == "ptr" and "noalias" in part else ""
            arguments.append(f"{self.c_type(kind)}{only} {self.value(kind, value) if value else ''}".strip())
        marks = [mark for word, mark in {"noreturn": "noreturn", "cold": "cold", "noinline": "noinline",
                                         "alwaysinline": "always_inline"}.items() if re.search(rf"\b{word}\b", rest)]
        marks = f"__attribute__(({', '.join(marks)})) " if marks else ""
        return f"{marks}{'inline ' if 'always_inline' in marks else ''}{self.c_type(result)} {identifier(name)}({', '.join(arguments) or 'void'})"

    def table(self, name, text):
        if not (found := re.search(r"\b(?:constant|global) (.*)", text)):
            raise Unknown(f"table: {name} = {text}")
        align = re.search(r", align (\d+)", text)
        kind, rest = take_type(found[1])
        if re.search(r"\bexternal\b", text):
            per_thread = "PER_THREAD " if "thread_local" in text else ""
            return f"extern {per_thread}{self.c_type(kind)} {identifier(name)};"
        first = split(rest)[0] if not rest.startswith('c"') else re.match(r'c"[^"]*"', rest).group()
        return (f"static const {self.c_type(kind)} {identifier(name)} __attribute__((aligned({align[1] if align else 1}))) = "
                f"{self.initial(kind, first)};")

    def initial(self, kind, text):
        if text.startswith('c"'):
            data = re.sub(rb"\\([0-9A-Fa-f]{2})", lambda m: bytes([int(m[1], 16)]), text[2:-1].encode("latin1"))
            return "{{" + ", ".join(str(byte) for byte in data) + "}}"
        if text == "zeroinitializer":
            return "{0}"
        if kind[0] in "%{[":
            inside = "{" + ", ".join(self.initial(*take_type(part)) for part in split(text[1:-1])) + "}"
            return "{" + inside + "}" if kind[0] == "[" else inside
        return self.value(kind, text)

    def translate(self, exports):
        for name in exports:
            self.want("@" + name)
        heads, tables, bodies = [], [], []
        while self.wanted:
            name = self.wanted.pop()
            if name in self.functions:
                if self.functions[name][1] is None:
                    raise Unknown(f"two different functions are named {name}")
                line, body = self.functions[name][1]
                try:
                    head = ("" if name[1:] in exports else "static ") + self.signature(line, name)
                    heads.append("FAST " + re.sub(r" v_\w+(?=[,)])", "", head) + ";")
                    bodies.append(self.body(re.sub(r"__attribute__\(\(.*?\)\) ", "", head), body))
                except Unknown as problem:
                    raise Unknown(f"{name}: {problem}") from None
            elif name in self.globals:
                if self.globals[name][1] is None:
                    raise Unknown(f"two different tables are named {name}")
                tables.append(self.table(name, self.globals[name][1]))
            elif name in self.declared:
                heads.append(self.signature(self.declared[name], name) + ";")
            else:
                raise Unknown(f"nothing defines {name}")
        return "\n".join([PRELUDE, *self.kind_text, *heads, *tables, *bodies]) + "\n"

    def body(self, head, lines):
        self.slots, self.types, self.slot_kinds = [], {}, {}
        label, code, phis = None, [], {}
        for line in lines:
            line = re.sub(r",? ![\w.]+ ![\w.]+|\s+#\d+$|\s*;.*$", "", line).strip()
            if not line:
                continue
            if found := re.fullmatch(r'([\w.$"-]+):', line):
                label = found[1]
                code.append(("label", label))
            elif found := re.fullmatch(rf"({NAME}) = phi (.*)", line):
                kind, rest = take_type(found[2])
                self.types[found[1]] = kind
                for value, source in re.findall(rf"\[ ?(.*?), (%[\w.$-]+) ?\]", rest):
                    phis.setdefault((source[1:], label), []).append((found[1], kind, value))
            else:
                code.append((label, line))
        out = []
        for at, line in code:
            if at == "label":
                out.append(f"L_{identifier('%' + line)}: ;")
            else:
                out.append("  " + self.statement(line, lambda to, at=at: self.jump(phis, at, to)))
        names = [f"  {self.c_type(kind)} {self.value(kind, name)};" for name, kind in self.types.items()]
        return "\n".join([head + " {", *self.slots, *names, *out, "}"])

    def jump(self, phis, source, target):
        moves = phis.get((source, target), [])
        first = [f"{self.c_type(kind)} n{i} = {self.value(kind, value)};" for i, (_, kind, value) in enumerate(moves)]
        then = [f"{self.value(kind, name)} = n{i};" for i, (name, kind, _) in enumerate(moves)]
        return "{ " + " ".join([*first, *then, f"goto L_{identifier('%' + target)};"]) + " }"

    def place(self, kind, pointer, align, volatile=""):
        """What `pointer` points at, as a value of this type."""
        c_kind = self.c_type(kind)
        natural = {"i1": 1, "ptr": 4, "float": 4, "double": 8}.get(kind, BITS.get(kind, 0) // 8)
        if natural and align < natural:
            raise Unknown(f"{kind} aligned to {align}")
        pointer = self.value("ptr", pointer)
        if not natural:
            pointer = f"__builtin_assume_aligned({pointer}, {align})"
        return f"*({volatile}{c_kind} *) {pointer}"

    def statement(self, line, jump):
        result, kind = None, None
        if found := re.match(rf"({NAME}) = (.*)", line):
            result, line = found[1], found[2]
        word, _, rest = line.partition(" ")
        if word in ("tail", "musttail", "notail"):
            word, _, rest = rest.partition(" ")
        kind, code = getattr(self, "do_" + word, self.do_other)(rest, word, jump)
        if word == "alloca":
            self.slot_kinds[self.value("ptr", result)] = split(rest)[0]
        if result is None:
            return code + ";"
        if kind == "void":
            raise Unknown(line)
        self.types[result] = kind
        return f"{self.value(kind, result)} = {code};"

    def do_other(self, rest, word, jump):
        raise Unknown(f"{word} {rest}")

    def do_alloca(self, rest, word, jump):
        parts = split(rest)
        if len(parts) != 2:
            raise Unknown(f"alloca {rest}")
        name = f"slot{len(self.slots)}"
        self.slots.append(f"  {self.c_type(parts[0])} {name} __attribute__(({parts[1].replace('align ', 'aligned(')})));")
        return "ptr", f"(char *) &{name}"

    def do_load(self, rest, word, jump):
        volatile = "volatile " if rest.startswith("volatile ") else ""
        kind, pointer, align = split(rest.removeprefix("volatile "))[:3]
        return kind, self.place(kind, take_argument(pointer)[1], int(align.split()[1]), volatile)

    def do_store(self, rest, word, jump):
        volatile = "volatile " if rest.startswith("volatile ") else ""
        value, pointer, align = split(rest.removeprefix("volatile "))[:3]
        kind, value = take_argument(value)
        place = self.place(kind, take_argument(pointer)[1], int(align.split()[1]), volatile)
        return "void", f"{place} = {self.value(kind, value)}"

    def do_getelementptr(self, rest, word, jump):
        while found := re.match(r"(?:inbounds|nuw|nusw) ", rest):
            rest = rest[found.end():]
        kind, pointer, *indexes = split(rest)
        base = self.value("ptr", take_argument(pointer)[1])
        first, *others = [take_argument(index) for index in indexes]
        path = ""
        whole = kind
        for index_kind, index in others:
            text, kind = self.member(kind, self.signed(index_kind, index) if kind[0] == "[" else index)
            path += text
        return "ptr", f"(char *) &(({self.c_type(whole)} *) {base})[{self.signed(*first)}]{path}"

    def signed(self, kind, value):
        if re.fullmatch(r"-?\d+", value):
            return value
        return f"(ptrdiff_t) (int{BITS[kind]}_t) {self.value(kind, value)}"

    def two(self, rest):
        kind, rest = take_type(rest)
        a, b = split(rest)
        return kind, self.value(kind, a), self.value(kind, b)

    def arithmetic(self, rest, word, jump):
        rest = re.sub(r"^(?:(?:nuw|nsw|exact|disjoint) )+", "", rest)
        kind, a, b = self.two(rest)
        c_kind = self.c_type(kind)
        sign = {"add": "+", "sub": "-", "mul": "*", "and": "&", "or": "|", "xor": "^", "shl": "<<", "lshr": ">>",
                "udiv": "/", "urem": "%", "ashr": ">>", "sdiv": "/", "srem": "%"}[word]
        if kind not in BITS or kind == "i1" and word not in ("and", "or", "xor"):
            raise Unknown(f"{word} {rest}")
        wide = "uint64_t" if kind == "i64" else "uint32_t"
        if word in ("ashr", "sdiv", "srem"):
            size = BITS[kind]
            b = b if word == "ashr" else f"(int{size}_t) {b}"
            return kind, f"({c_kind}) ((int{size}_t) {a} {sign} {b})"
        return kind, f"({c_kind}) (({wide}) {a} {sign} ({wide}) {b})"

    do_add = do_sub = do_mul = do_and = do_or = do_xor = do_shl = do_lshr = do_ashr = arithmetic
    do_udiv = do_urem = do_sdiv = do_srem = arithmetic

    def real(self, rest, word, jump):
        kind, a, b = self.two(rest)
        return kind, f"{a} {({'fadd': '+', 'fsub': '-', 'fmul': '*', 'fdiv': '/'})[word]} {b}"

    do_fadd = do_fsub = do_fmul = do_fdiv = real

    def do_fneg(self, rest, word, jump):
        kind, value = take_type(rest)
        return kind, f"-{self.value(kind, value)}"

    def do_icmp(self, rest, word, jump):
        how, _, rest = rest.partition(" ")
        kind, a, b = self.two(rest)
        sign = {"eq": "==", "ne": "!=", "gt": ">", "ge": ">=", "lt": "<", "le": "<="}[how if how in ("eq", "ne") else how[1:]]
        if how[0] == "s":
            a, b = (f"(int{BITS[kind]}_t) {side}" for side in (a, b))
        return "i1", f"{a} {sign} {b}"

    def do_fcmp(self, rest, word, jump):
        how, _, rest = rest.partition(" ")
        _, a, b = self.two(rest)
        code = {"oeq": "{a} == {b}", "ogt": "{a} > {b}", "oge": "{a} >= {b}", "olt": "{a} < {b}", "ole": "{a} <= {b}",
                "une": "{a} != {b}", "ult": "!({a} >= {b})", "ule": "!({a} > {b})", "ugt": "!({a} <= {b})",
                "uge": "!({a} < {b})", "uno": "__builtin_isunordered({a}, {b})"}.get(how)
        if not code:
            raise Unknown(f"fcmp {how}")
        return "i1", code.format(a=a, b=b)

    def cast(self, rest, word, jump):
        kind, rest = take_type(rest)
        value, target = rest.rsplit(" to ", 1)
        value, c_kind = self.value(kind, value), self.c_type(target)
        if word in ("sext", "sitofp"):
            if kind == "i1":
                raise Unknown(f"{word} i1")
            return target, f"({c_kind}) (int{BITS[kind]}_t) {value}"
        if word == "trunc" and target == "i1":
            return target, f"({value} & 1) != 0"
        if word == "ptrtoint":
            return target, f"({c_kind}) (uintptr_t) {value}"
        if word == "inttoptr":
            return target, f"(char *) (uintptr_t) {value}"
        if word == "bitcast":
            return target, f"((union {{ {self.c_type(kind)} from; {c_kind} to; }}) {{ {value} }}).to"
        return target, f"({c_kind}) {value}"

    do_zext = do_sext = do_trunc = do_uitofp = do_sitofp = do_fpext = do_fptrunc = do_ptrtoint = do_inttoptr = do_bitcast = cast

    def do_select(self, rest, word, jump):
        condition, a, b = (take_argument(part) for part in split(rest))
        return a[0], f"{self.value(*condition)} ? {self.value(*a)} : {self.value(*b)}"

    def do_extractvalue(self, rest, word, jump):
        whole, *indexes = split(rest)
        kind, value = take_argument(whole)
        code = self.value(kind, value)
        for index in indexes:
            text, kind = self.member(kind, index)
            code += text
        return kind, code

    def do_insertvalue(self, rest, word, jump):
        whole, part, index = split(rest)
        kind, value = take_argument(whole)
        text, _ = self.member(kind, index)
        c_kind = self.c_type(kind)
        return kind, f"({{ {c_kind} n = {self.value(kind, value)}; n{text} = {self.value(*take_argument(part))}; n; }})"

    def do_br(self, rest, word, jump):
        labels = re.findall(r"label %([\w.$-]+)", rest)
        if len(labels) == 1:
            return "void", jump(labels[0])
        condition = self.value(*take_argument(split(rest)[0]))
        return "void", f"if ({condition}) {jump(labels[0])} else {jump(labels[1])}"

    def do_switch(self, rest, word, jump):
        head, cases = re.fullmatch(r"(.*?) \[(.*)\]", rest).groups()
        value, other = split(head)
        kind, value = take_argument(value)
        cases = [f"case {self.value(kind, number)}: {jump(to)}" for number, to in
                 re.findall(r"i\d+ (-?\d+), label %([\w.$-]+)", cases)]
        return "void", f"switch ({self.value(kind, value)}) {{ {' '.join(cases)} default: {jump(other[7:])} }}"

    def do_ret(self, rest, word, jump):
        kind, value = take_type(rest)
        return "void", "return" if kind == "void" else f"return {self.value(kind, value)}"

    def do_unreachable(self, rest, word, jump):
        return "void", "__builtin_unreachable()"

    def do_call(self, rest, word, jump):
        rest = re.sub(r"^(?:(?:fastcc|noundef|nonnull|noalias|nnan|ninf|nsz|contract) )+", "", rest)
        kind, rest = take_type(rest)
        name = re.match(NAME, rest).group()
        inside = rest[len(name) + 1:closing(rest, len(name))]
        parts = split(inside)
        arguments = [take_argument(part) for part in parts]
        if name.startswith("@llvm."):
            return self.built_in(kind, name[6:], parts, arguments)
        values = ", ".join(self.value(*argument) for argument in arguments)
        if name[0] == "%":
            types = ", ".join(self.c_type(argument[0]) for argument in arguments) or "void"
            return kind, f"(({self.c_type(kind)} (*)({types})) {self.value('ptr', name)})({values})"
        return kind, f"{self.want(name)}({values})"

    def built_in(self, kind, name, parts, arguments):
        if name.startswith(("lifetime.", "assume")):
            return "void", "(void) 0"
        values = [self.value(*argument) for argument in arguments]
        if name.startswith("threadlocal.address"):
            return "ptr", values[0]
        if name == "trap":
            return "void", "__builtin_trap()"
        if found := re.match(r"mem(cpy|move|set)\.", name):
            aligned = [1] * (1 if found[1] == "set" else 2)
            for i in range(len(aligned)):
                if align := re.search(r"\balign (\d+)", parts[i]):
                    aligned[i] = int(align[1])
            # GCC keeps a small value in registers when it is copied as what it is, but not when it is copied as bytes.
            if found[1] != "set" and re.fullmatch(r"\d+ull", values[2]):
                for kind in (self.slot_kinds.get(value) for value in values[:2]):
                    if kind and self.layout(kind)[0] == int(values[2][:-3]) <= 64 and self.layout(kind)[1] <= min(aligned):
                        return "void", f"*({self.c_type(kind)} *) {values[0]} = *({self.c_type(kind)} *) {values[1]}"
            for i, align in enumerate(aligned):
                values[i] = f"__builtin_assume_aligned({values[i]}, {align})"
            return "void", f"__builtin_mem{found[1]}({', '.join(values[:2])}, (size_t) {values[2]})"
        if found := re.fullmatch(r"([su])(add|sub|mul)\.with\.overflow\.i(\d+)", name):
            whole = ("int" if found[1] == "s" else "uint") + f"{found[3]}_t"
            return kind, (f"({{ {self.c_type(kind)} n; n.m1 = __builtin_{found[2]}_overflow(({whole}) {values[0]}, "
                          f"({whole}) {values[1]}, ({whole} *) &n.m0); n; }})")
        if found := re.fullmatch(r"([su])(min|max)\.i(\d+)", name):
            whole = ("int" if found[1] == "s" else "uint") + f"{found[3]}_t"
            a, b = (f"({whole}) {value}" for value in values)
            return kind, f"{a} {'<' if found[2] == 'min' else '>'} {b} ? {values[0]} : {values[1]}"
        simple = {"sqrt.f32": "__builtin_sqrtf({})", "fabs.f32": "__builtin_fabsf({})", "sqrt.f64": "__builtin_sqrt({})",
                  "fabs.f64": "__builtin_fabs({})", "fptosi.sat.i32.f32": "to_int({})",
                  "fptoui.sat.i32.f32": "to_uint({})"}
        if name in simple:
            return kind, simple[name].format(*values)
        raise Unknown(f"llvm.{name}")


def to_c(files, exports):
    try:
        return Translator(files).translate(exports)
    except Unknown as problem:
        sys.exit(f"to_c.py doesn't know this yet: {problem}")
