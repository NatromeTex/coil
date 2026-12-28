#!/usr/bin/env python3
"""Does completion offer the annotation arguments that sema takes?

    python3 tests/ide/args.py [path/of/coil]

Gives every annotation an argument it cannot have, and compares the names in
sema's message with those completion offers (ide.c's table). Fails on a
difference. Annotations whose messages list nothing are not compared.
"""
import pathlib
import re
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
coil = str(pathlib.Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else ROOT / "bin" / "coil")
table = (ROOT / "compiler/src/ide.c").read_text()
table = table[table.index("} annotation_arguments[] = {"):table.index("/* In an annotation's parentheses")]
NAMES = re.findall(r'\{"(\w+)",', table)
PACKAGES = dict((q.rsplit(".", 1)[1], q) for q in re.findall(r'\{"(coil\.[\w.]+)", LIB_', (ROOT / "compiler/src/sema.c").read_text()))


PLACES = ("method", "class", "param", "component", "field", "bean", "entity", "column", "one", "many", "joined",
          "jointable", "index", "unique", "query", "queryparam")


def program(name, place):
    """A project with @name(zz = 1) put at `place`."""
    on = dict.fromkeys(PLACES, "")
    on[place] = "@%s(zz = 1)" % name
    for table, argument in (("index", "indexes"), ("unique", "uniqueConstraints")):
        if on[table]:
            on["entity"] = "@Table(%s = %s)" % (argument, on[table])
    on["mark"] = "" if on["entity"].startswith("@Entity") else "@Entity"
    imports = "".join("import %s;\n" % q for q in PACKAGES.values())
    return """module t;

import coil.util.List;
%(imports)s
%(class)s
@RestController
public class A {
    %(method)s
    @Get("/{id}")
    public String get(%(param)s @PathVariable Int id) { return ""; }
}

%(component)s
@Component
class B {
    %(field)s
    private String text;
    %(bean)s
    public String make() { return ""; }
}

%(entity)s
%(mark)s
class C {
    @Id private Int id;
    %(column)s
    private String name;
    %(one)s
    private D one;
    %(many)s
    private List<D> many;
    @ManyToOne %(joined)s
    private D joined;
    @ManyToMany %(jointable)s
    private List<D> table;
}

@Entity
class D {
    @Id private Int id;
}

@Repository
interface R extends JpaRepository<C, Int> {
    %(query)s
    Int first();
    @Query("select count(*) from c where id = :a")
    Int second(%(queryparam)s Int a);
}
""" % dict(on, imports=imports)


def ask(op, text, offset):
    data = text.encode()
    request = b"case %s 1 0 %d\nfile t/A.cl %d\n" % (op.encode(), offset, len(data)) + data
    return subprocess.run([coil, "ide", "batch"], input=request, capture_output=True, check=True).stdout.decode()


failed = 0
compared = []
for name in NAMES:
    if name not in PACKAGES:
        print("not a library annotation:", name)
        failed += 1
        continue
    message = None
    for place in PLACES:
        text = program(name, place)
        found = re.search(r"@%s has no argument 'zz' \(it takes ([^)]*)\)" % name, ask("check", text, 0))
        if found:
            message = found.group(1)
            break
    if message is None:
        continue
    compared.append(name)
    takes = set(re.split(r", | or | and |/", message)) - {""}
    offset = text.index("zz = 1")
    text = text.replace("zz = 1", "")
    offered = set(re.findall(r"^0 variable (\w+) :", ask("complete", text, offset), re.M))
    if name in ("PageableDefault", "SortDefault"):
        offered.discard("value")  # sema's message leaves it out
    if takes != offered:
        print("@%s: sema takes %s, completion offers %s" % (name, sorted(takes), sorted(offered)))
        failed += 1
print("%d of %d annotations compared, %d differ" % (len(compared), len(NAMES), failed))
print("not compared:", " ".join(n for n in NAMES if n not in compared))
sys.exit(1 if failed else 0)
