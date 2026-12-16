#!/usr/bin/env python3
"""Second opinion on the import counts: regexes on comment-free text, and Python's own parser for Python.

usage: compare.py <results folder> <differences.tsv> <repository>...   (repositories must be git clones)
Compares the imported names file by file, prints totals per language and writes every difference to the .tsv.
"""
import ast, collections, csv, os, re, subprocess, sys, warnings

warnings.filterwarnings("ignore")
EXT = {}
for lang, exts in {
    "java": "java", "scala": "scala sc sbt", "kotlin": "kt kts", "python": "py pyi pyw", "go": "go", "csharp": "cs",
    "javascript": "js jsx mjs cjs", "typescript": "ts mts cts tsx", "vue/svelte": "vue svelte", "rust": "rs",
    "ruby": "rb rake ru gemspec", "php": "php phtml", "c": "c h", "cpp": "cc cpp cxx hh hpp hxx inl ipp tpp"}.items():
    EXT.update({"." + e: lang for e in exts.split()})

STRING = r'"""[\s\S]*?"""|(?:@\$?|\$@)"(?:[^"]|"")*"|"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])*\'|`(?:\\.|[^`\\])*`'
C_COMMENT = re.compile(STRING + r"|(/\*[\s\S]*?\*/|//[^\n]*)")
C_ONLY = re.compile(r'"(?:\\[\s\S]|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])*\'|(/\*[\s\S]*?\*/|//[^\n]*)')
RUST_COMMENT = re.compile(r'r(#*)"[\s\S]*?"\1|"(?:\\[\s\S]|[^"\\])*"|(/\*[\s\S]*?\*/|//[^\n]*)')


def strip(text, pattern):
    """Blank out comments, and multi-line strings, which can hold code examples."""
    def blank(m):
        s = m.group(0)
        if m.group(m.lastindex or 0) == s and m.lastindex: return re.sub(r"[^\n]", " ", s)
        return re.sub(r"[^\n]", " ", s) if "\n" in s else s
    return pattern.sub(blank, text)


def squeeze(s): return re.sub(r"[\s`]", "", s)


def split_top(s):
    out, depth, cur = [], 0, ""
    for ch in s.replace("=>", "\0"):  # the arrow of Scala's {A => B} is not a bracket
        depth += (ch in "{(<") - (ch in "})>")
        if ch == "," and not depth: out.append(cur); cur = ""
        else: cur += ch
    return [x.strip().replace("\0", "=>") for x in out + [cur] if x.strip()]


def java(t):
    for m in re.finditer(r"^[ \t;]*import\s+(?:static\s+)?([\w.$\s]+?)(\s*\.\s*\*)?\s*;", strip(t, C_COMMENT), re.M): yield squeeze(m[1])


def kotlin(t):
    for m in re.finditer(r"^[ \t]*import[ \t]+([\w.`]+?)(\.\*)?(?:[ \t]+as[ \t]+\w+)?[ \t]*;?[ \t]*$", strip(t, C_COMMENT), re.M): yield squeeze(m[1])


def scala(t):
    for m in re.finditer(r"(?:^|[;{])[ \t]*(?:import|export)[ \t]+([\w.$`]+(?:\{[^}]*\}|[^\n;{}]*)(?:,[ \t]*[\w.$`]+(?:\{[^}]*\})?)*)", strip(t, C_COMMENT), re.M):
        for part in split_top(m[1]):
            if "{" in part:
                base, inner = part.rstrip("}").split("{", 1)
                for item in split_top(inner):
                    bits = re.split(r"\s*=>\s*|\s+as\s+", item)
                    if bits[-1] == "_" and len(bits) > 1: continue
                    yield squeeze(base).rstrip(".") if bits[0] in ("_", "*") or bits[0].startswith("given") else squeeze(base + bits[0])
            else:
                yield re.sub(r"\.(_|\*|given)$", "", squeeze(re.split(r"\s+as\s+", part)[0]))


def python(t):
    for n in ast.walk(ast.parse(t)):
        if isinstance(n, ast.Import): yield from (a.name for a in n.names)
        elif isinstance(n, ast.ImportFrom): yield "." * n.level + (n.module or "")
        elif isinstance(n, ast.Call) and ast.unparse(n.func) in ("__import__", "import_module", "importlib.import_module") \
                and n.args and isinstance(n.args[0], ast.Constant): yield n.args[0].value


def js(t):
    t = strip(t, C_COMMENT)
    lit = r"""(?:'([^'\n]+)'|"([^"\n]+)"|`([^`$\n]+)`)"""
    for pattern in (r"^[ \t;]*import\s*(?:[\w$*{][^'\"`;()=]*?\bfrom\s*)?" + lit, r"^[ \t;}]*export\s*(?:type\s*)?(?:\*|\{)[^'\"`;()=]*?\bfrom\s*" + lit,
                    r"(?<![\w$.])(?:import|require|require\.resolve)\s*\(\s*" + lit + r"\s*[,)]"):
        for m in re.finditer(pattern, t, re.M): yield m[1] or m[2] or m[3]


def vue(t):
    for m in re.finditer(r"<script[^>]*>([\s\S]*?)</script", t, re.I): yield from js(m[1])


def go(t):
    t = strip(t, C_COMMENT)
    for m in re.finditer(r"^import\s*(?:\(([^)]*)\)|([^\n]*))", t, re.M):
        for s in re.finditer(r'["`]([^"`]+)["`]', m[1] or m[2] or ""): yield s[1]


def csharp(t):
    t = re.sub(r"^[ \t]*#[^\n]*", "", strip(t, C_COMMENT), flags=re.M)  # generated code puts #line between the words
    for m in re.finditer(r"^[ \t﻿]*(?:global\s+)?using\s+(?:static\s+)?(?:unsafe\s+)?(?:@?\w+\s*=\s*)?((?!var\b|await\b)[\w.:@]+(?:\s*<[^;=]*>)?[\w.\[\]?*]*)\s*;", t, re.M):
        yield re.sub("^global::|<.*", "", squeeze(m[1]))


def rust(t):
    t = strip(t, RUST_COMMENT)
    def walk(s, prefix):
        for part in split_top(s):
            part = re.sub(r"\s+as\s+\w+$", "", part)
            if "{" in part:
                base, inner = part.split("{", 1)
                yield from walk(inner.rstrip()[:-1], prefix + squeeze(base))
            else:
                full = prefix + squeeze(part)
                yield re.sub(r"^::|::(self|\*)$", "", full)
    for m in re.finditer(r"^[ \t]*(?:pub(?:\([^)]*\))?\s+)?use\s+([^;]+);", t, re.M): yield from walk(m[1], "")
    for m in re.finditer(r"^[ \t]*(?:pub\s+)?extern\s+crate\s+(\w+)", t, re.M): yield m[1]


def ruby(t):
    t = re.sub(r"^=begin[\s\S]*?^=end", "", t, flags=re.M)
    t = re.split(r"^__END__$", t, flags=re.M)[0]
    for m in re.finditer(r"""^[^#\n'"]*?(?<![\w.:])(?:Kernel\.)?(?:require|require_relative|load)[ \t(]+(?:'([^'\n]+)'|"([^"#\n]+)")""", t, re.M): yield m[1] or m[2]
    for m in re.finditer(r"""^[^#\n]*?(?<![\w.])autoload[ \t(]+:\w+,\s*['"]([^'"#\n]+)""", t, re.M): yield m[1]


def php(t):
    t = re.sub(r"^[ \t]*#(?!\[)[^\n]*", "", strip(t, C_COMMENT), flags=re.M)
    for m in re.finditer(r"^(?:<\?php)?[ \t]*use\s+(function\s+|const\s+)?([\w\\\s,]+)(\{[^}]*\})?\s*;", t, re.M):  # column 0: trait use is indented
        if re.match(r"[ \t]", m[0]): continue
        for item in split_top(m[3].strip("{}") if m[3] else m[2]):
            item = re.sub(r"^(function|const)\s+|\s+as\s+\w+$", "", item)
            yield ((m[2].strip() if m[3] else "") + item).lstrip("\\")
    for m in re.finditer(r"""(?<![\w$>:'"-])(?:include|require)(?:_once)?[ \t(]+(__DIR__\s*\.\s*)?['"]([^'"$\n]+)['"]\s*[;),]""", t): yield ("." if m[1] else "") + m[2]


def c(t):
    t = strip(t, C_ONLY)
    for m in re.finditer(r'^[ \t﻿]*#[ \t]*(?:include|include_next|import)[ \t]*(?:<([^>\n]+)>|"([^"\n]+)")', t, re.M): yield m[1] or m[2]


READ = {"java": java, "scala": scala, "kotlin": kotlin, "python": python, "javascript": js, "typescript": js, "vue/svelte": vue,
        "go": go, "csharp": csharp, "rust": rust, "ruby": ruby, "php": php, "c": c, "cpp": c}


def main(results, diff_path, *repos):
    total = collections.defaultdict(lambda: [0, 0, 0, 0, 0, 0])  # files, ours, theirs, only ours, only theirs, unreadable
    with open(diff_path, "w") as diff:
        for repo in repos:
            repo = repo.rstrip("/")
            ours = collections.defaultdict(collections.Counter)
            with open(os.path.join(results, os.path.basename(repo) + "-imports.csv"), newline="", encoding="utf-8") as f:
                for row in csv.DictReader(f): ours[row["file"]][row["import"]] += 1
            skipped = []
            with open(os.path.join(results, "import-miner-report.csv"), newline="", encoding="utf-8") as f:
                skipped = [r["path"] + "/" for r in csv.DictReader(f) if r["project"] == os.path.basename(repo) and r["problem"] == "skipped_folder"]
            listed = subprocess.run(["git", "-C", repo, "ls-files", "-z"], capture_output=True, check=True).stdout.decode().split("\0")
            for path in listed:
                lang = EXT.get(os.path.splitext(path)[1].lower()) or ("ruby" if os.path.basename(path) == "Rakefile" else None)
                full = os.path.join(repo, path)
                if not lang or os.path.islink(full) or not os.path.isfile(full) or any(path.startswith(s) for s in skipped) or "node_modules/" in path: continue
                raw = open(full, "rb").read()
                text = raw.decode("utf-16" if raw[:2] in (b"\xff\xfe", b"\xfe\xff") else "utf-8-sig", "replace").replace("\r\n", "\n")
                row, mine = total[lang], ours.pop(path, collections.Counter())
                try: theirs = collections.Counter(READ[lang](text))
                except (SyntaxError, ValueError) as e:
                    row[5] += 1; diff.write(f"unparsed\t{repo}/{path}\t{lang}\t{e}\t{sum(mine.values())} ours\n"); continue
                row[0] += 1; row[1] += sum(mine.values()); row[2] += sum(theirs.values())
                for side, extra in ((3, mine - theirs), (4, theirs - mine)):
                    for name, n in extra.items():
                        row[side] += n; diff.write(f"{'only_ours' if side == 3 else 'only_check'}\t{repo}/{path}\t{lang}\t{name}\t{n}\n")
            for path, names in ours.items(): diff.write(f"not_in_git\t{repo}/{path}\t\t\t{sum(names.values())}\n")
    print(f"{'language':12}{'files':>8}{'ours':>9}{'check':>9}{'only ours':>11}{'only check':>12}{'unparsed':>10}")
    for lang, row in sorted(total.items()): print(f"{lang:12}{row[0]:8}{row[1]:9}{row[2]:9}{row[3]:11}{row[4]:12}{row[5]:10}")


main(*sys.argv[1:])
