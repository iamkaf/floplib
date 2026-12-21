/* pack/exe.c: the shells' packers, part of pack.c (which includes it):
   a game's Linux and Windows executables, as linked, packed into ones
   that unpack themselves. linux/pack.py and windows/pack.py are the
   reference, which say the files these write and what they refuse; these
   make their bytes, and their parts files, byte for byte (tests/pack.py)
   when built with liblzma, and the same files but for the stream's bytes
   on the LZMA SDK's encoder.

       flop-pack linux LINKED.ELF LINKED.MAP OUT        (linux/build runs it)
       flop-pack windows LINKED.EXE LINKED.MAP OUT.EXE [--icon PNG]
                                                        (windows/build runs it)

   The program's member is Heddle's, its code split into streams, at the
   setting a core's image takes (CORE, in pack.c), read back by Heddle's
   reader before it is written. */

#define FNV_SEED 0x811C9DC5u    /* the stubs' (linux/stub.c, windows/stub.c) */

/* ---- what both share ---- */

/* The member of mem, n bytes, its code at [lo, hi), and the scratch it
   asks for, unpacked again to prove it. */
static uint32_t exe_member(buf *packed, const uint8_t *mem, size_t n, size_t lo, size_t hi)
{
    buf fields = { 0 }, tokens = { 0 };
    tables();
    split(&fields, mem, n, lo, hi, &tokens);
    member(packed, &fields, n, st[OP].b, &tokens, &CORE);
    free(fields.b), free(tokens.b);
    uint32_t scratch = load4(packed->b + 8);
    uint8_t *back = malloc(n + 1), *room = calloc((size_t)scratch + 1, 1);
    if (!back || !room)
        stop("out of memory");
    if (heddle_decode(packed->b, (uint32_t)packed->n, back, (uint32_t)n, room, scratch) || memcmp(back, mem, n))
        stop("the packed program does not unpack to itself");
    free(back), free(room);
    return scratch;
}

/* A part of a file, (kind, label), and the bytes each has, in the order
   each first appears: the Python's dict of them. */
typedef struct {
    const char *kind;
    char *label;
    uint64_t n;
} exe_part;

typedef struct {
    exe_part p[256];
    int n;
} parts_tally;

static int part_of(parts_tally *t, const char *kind, const char *label)
{
    for (int i = 0; i < t->n; i++)
        if (!strcmp(t->p[i].kind, kind) && !strcmp(t->p[i].label, label))
            return i;
    if (t->n == 256)
        stop("more than 256 parts");
    t->p[t->n] = (exe_part){ kind, text("%s", label), 0 };
    return t->n++;
}

static void add_part(parts_tally *t, const char *kind, const char *label, uint64_t n)
{
    t->p[part_of(t, kind, label)].n += n;
}

static void free_tally(parts_tally *t)
{
    for (int i = 0; i < t->n; i++)
        free(t->p[i].label);
    t->n = 0;
}

static void line(buf *b, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(NULL, 0, fmt, ap);
    va_end(ap);
    grow(b, (size_t)n + 1);
    va_start(ap, fmt);
    vsnprintf((char *)b->b + b->n, (size_t)n + 1, fmt, ap);
    va_end(ap);
    b->n += (size_t)n;
    put1(b, '\n');
}

/* The tally's lines, "BYTES     KIND     LABEL", indented by two under the
   program: Python's f"{n:<9,} {k:8} {lab}" and f"  {n:<7,} {k:8} {lab}". */
static void tally_lines(buf *b, const parts_tally *t, int indent)
{
    for (int i = 0; i < t->n; i++)
        line(b, indent ? "  %-7s %-8s %s" : "%-9s %-8s %s", commas(t->p[i].n), t->p[i].kind, t->p[i].label);
}

/* An object of the program, by its file name: its kind and the source
   it is named after; any other is the core's, linked in, named after its
   source as Python's obj[:-2] + ".c" names it. */
static const char *obj_kind(const char *const (*known)[3], const char *obj, char **label)
{
    for (int i = 0; known[i][0]; i++)
        if (!strcmp(known[i][0], obj)) {
            *label = text("%s", known[i][2]);
            return known[i][1];
        }
    size_t n = strlen(obj);
    *label = text("%.*s.c", (int)(n < 2 ? 0 : n - 2), obj);
    return "core";
}

static void put2(buf *x, unsigned v)
{
    put1(x, v & 255), put1(x, v >> 8 & 255);
}

static void put8(buf *x, uint64_t v)
{
    put4(x, (uint32_t)v), put4(x, (uint32_t)(v >> 32));
}

static void write_text(const char *path, const buf *b)
{
    save(path, b->b, b->n);
}

/* ======== Linux: linux/pack.py ======== */

#define HEAD (64 + 2 * 56)      /* also in packed.ld */

static const char *const LINUX_OBJ[][3] = {
    { "unpack.o", "decoder", "unpack.c" }, { "unsplit.o", "decoder", "unsplit.c" },
    { "image.o", "shell", "image.c" }, { "rt.o", "shell", "rt.c" }, { "main.o", "shell", "main.c" },
    { "stub.o", "shell", "stub.c" }, { "card.o", "shell", "card.c" }, { NULL, NULL, NULL },
};

typedef struct {
    int found;
    uint32_t type;
    uint64_t addr, off, size;
} elf_sec;

/* The input sections in [start, start + size) into t, and what none
   covers as alignment. */
static void linux_tally(parts_tally *t, const span *spans, size_t nspans, uint64_t start, uint64_t size)
{
    uint64_t covered = 0;
    for (size_t i = 0; i < nspans; i++)
        if (start <= spans[i].addr && spans[i].addr < start + size) {
            char *label;
            const char *kind = obj_kind(LINUX_OBJ, spans[i].obj, &label);
            add_part(t, kind, label, spans[i].size);
            free(label);
            covered += spans[i].size;
        }
    if (size > covered)
        add_part(t, "padding", "alignment", size - covered);
}

static int pack_linux(int argc, char **argv)
{
    if (argc != 3)
        stop("usage: flop-pack linux LINKED.ELF LINKED.MAP OUT");
    const char *src = argv[0], *mapfile = argv[1], *out = argv[2];
    buf img = { 0 };
    load(&img, src);
    elf = img.b, elf_n = img.n;
    if (elf_n < 20 || memcmp(elf, "\x7f" "ELF\x02", 5) || at_elf(16, 2) != 2 || at_elf(18, 2) != 62)
        stop("not an x86-64 ELF executable");
    uint64_t entry = at_elf(24, 8), shoff = at_elf(40, 8), shnum = at_elf(60, 2), shstrndx = at_elf(62, 2);
    if (!shnum || shoff + 64 * shnum > elf_n)
        stop("no section headers");
    if (shstrndx >= shnum)
        stop("the ELF file is cut short");
    uint64_t names = at_elf(shoff + 64 * shstrndx + 24, 8);

    /* The sections packed.ld makes, and what each must be: the last of
       each name, as a dict keeps them. */
    static const char *const known[4] = { ".data", ".prog", ".bss", ".stub" };
    static const uint32_t types[4] = { 1, 1, 8, 1 };      /* PROGBITS, PROGBITS, NOBITS, PROGBITS */
    elf_sec secs[4] = { { 0 } };
    symbol *syms = NULL;
    size_t nsyms = 0;
    for (uint64_t i = 0; i < shnum; i++) {
        uint64_t h = shoff + 64 * i;
        const char *name = cstr(names + at_elf(h, 4));
        uint32_t type = (uint32_t)at_elf(h + 4, 4);
        uint64_t flags = at_elf(h + 8, 8), addr = at_elf(h + 16, 8), off = at_elf(h + 24, 8),
                 size = at_elf(h + 32, 8), link = at_elf(h + 40, 4);
        if (type == 2) {                                  /* the symbols */
            if (link >= shnum)
                stop("the ELF file is cut short");
            uint64_t strs = at_elf(shoff + 64 * link + 24, 8);
            for (uint64_t o = off; o < off + size; o += 24) {
                uint64_t n = at_elf(o, 4), value = at_elf(o + 8, 8);
                if (!n)
                    continue;
                if (!(nsyms & (nsyms + 1)) && !(syms = realloc(syms, (2 * nsyms + 2) * sizeof *syms)))
                    stop("out of memory");
                syms[nsyms] = (symbol){ cstr(strs + n), value, nsyms };
                nsyms++;
            }
        }
        if (flags & 2 && size) {                          /* allocated */
            int k = 0;
            while (k < 4 && strcmp(known[k], name))
                k++;
            if (k == 4 || types[k] != type)
                stop("section %s is not one pack was written for (.data, .prog, .bss, .stub); "
                     "packed.ld lets nothing else through", name);
            if (type == 1 && (off > elf_n || size > elf_n - off))
                stop("%s runs past the end of the file", name);
            secs[k] = (elf_sec){ 1, type, addr, off, size };
        }
    }
    for (int k = 1; k < 4; k++)
        if (!secs[k].found)
            stop("no section %s", known[k]);
    static const char *const need[8] = { "__prog", "__prog_size", "__code", "__code_size", "__file", "__stream",
                                         "__scratch", "__text_end" };
    uint64_t v[8];
    for (int k = 0; k < 8; k++) {
        size_t i = nsyms;
        while (i && strcmp(syms[i - 1].name, need[k]))
            i--;
        if (!i)
            stop("no symbol %s", need[k]);
        v[k] = syms[i - 1].value;
    }
    uint64_t start = v[0], prog_size = v[1], code = v[2], code_size = v[3], top = v[4], stream_at = v[5],
             scratch_at = v[6], text_end = v[7];
    elf_sec *data = secs[0].found ? &secs[0] : NULL, *prog = &secs[1], *bss = &secs[2], *stub = &secs[3];
    uint64_t end = bss->addr + bss->size;
    /* What the stub assumes: the program from __prog, .data first and
       .prog on a page of its own, the bss on pages after it, the stub and
       the stream mapped from __file, just past the headers. */
    if (start % PAGE || code % PAGE || top % PAGE || prog->addr != code || code_size != prog->size
        || prog_size != code + prog->size - start
        || (data && !(start <= data->addr && data->addr + data->size <= code)) || (!data && code != start)
        || bss->addr % PAGE || bss->addr < code + prog->size || top < end
        || !(bss->addr <= scratch_at && scratch_at <= end) || !(code <= text_end && text_end <= code + prog->size)
        || stub->addr != top + HEAD || stream_at != stub->addr + stub->size
        || !(stub->addr <= entry && entry < stub->addr + stub->size))
        stop("the sections are not where packed.ld puts them");

    uint8_t *mem = calloc(prog_size + 1, 1);
    if (!mem)
        stop("out of memory");
    for (int k = 0; k < 2; k++) {
        elf_sec *s = k ? prog : data;
        if (s)
            memcpy(mem + (s->addr - start), elf + s->off, s->size);
    }
    buf stream = { 0 };
    uint32_t scratch = exe_member(&stream, mem, prog_size, code - start, text_end - start);
    if (end - scratch_at < scratch)
        stop("the bss past __scratch holds %s bytes, less than the program's %s bytes of streams",
             commas(end - scratch_at), commas(scratch));

    buf hashed = { 0 }, file = { 0 };
    put4(&hashed, scratch);
    put(&hashed, stream.b, stream.n);
    uint32_t h = fnv(hashed.b, hashed.n, FNV_SEED);
    uint64_t size = HEAD + stub->size + 4 + hashed.n;
    static const uint8_t ident[16] = { 0x7f, 'E', 'L', 'F', 2, 1, 1 };
    put(&file, ident, 16);
    put2(&file, 2), put2(&file, 62), put4(&file, 1);
    put8(&file, entry), put8(&file, 64), put8(&file, 0);
    put4(&file, 0), put2(&file, 64), put2(&file, 56), put2(&file, 2), put2(&file, 0), put2(&file, 0), put2(&file, 0);
    /* 1: the program, no bytes in the file, read and write; 2: the file
       itself, mapped at __file, read and execute. */
    put4(&file, 1), put4(&file, 6), put8(&file, 0), put8(&file, start), put8(&file, start), put8(&file, 0);
    put8(&file, end - start), put8(&file, PAGE);
    put4(&file, 1), put4(&file, 5), put8(&file, 0), put8(&file, top), put8(&file, top), put8(&file, size);
    put8(&file, size), put8(&file, PAGE);
    put(&file, elf + stub->off, stub->size);
    put4(&file, h);
    put(&file, hashed.b, hashed.n);
    save(out, file.b, file.n);
#ifndef _WIN32
    chmod(out, 0755);           /* a fresh file is not executable otherwise */
#endif

    /* OUT.parts. Exact, but for the share of the stream each part of the
       program gets, which a reader estimates from these unpacked sizes.
       The zeros between .data and .prog are left out of them: they cost
       the stream next to nothing. */
    size_t nspans;
    span *spans = ld_map(mapfile, &nspans);
    buf b = { 0 };
    parts_tally t = { .n = 0 };
    line(&b, "# %s, written by floplib/linux/pack", out);
    line(&b, "%-9s format   headers", commas(HEAD));
    linux_tally(&t, spans, nspans, stub->addr, stub->size);
    tally_lines(&b, &t, 0);
    free_tally(&t);
    line(&b, "%-9s format   hash and size", commas(8));
    line(&b, "%-9s packed   program, unpacked to %s bytes", commas(stream.n),
         commas(prog->size + (data ? data->size : 0)));
    linux_tally(&t, spans, nspans, prog->addr, prog->size);
    if (data) {
        parts_tally d = { .n = 0 };
        linux_tally(&d, spans, nspans, data->addr, data->size);
        for (int i = 0; i < d.n; i++)
            add_part(&t, d.p[i].kind, d.p[i].label, d.p[i].n);
        free_tally(&d);
    }
    tally_lines(&b, &t, 1);
    free_tally(&t);
    char *parts_path = text("%s.parts", out);
    write_text(parts_path, &b);
    printf("%s: %llu bytes; program %llu bytes packed to %zu, stub and decoder %llu, headers %d, hash and size 8\n",
           out, (unsigned long long)size, (unsigned long long)prog_size, stream.n,
           (unsigned long long)stub->size, HEAD);
    free_spans(spans, nspans);
    free(parts_path), free(b.b), free(file.b), free(hashed.b), free(stream.b), free(mem), free(syms), free(img.b);
    return 0;
}

/* ======== Windows: windows/pack.py ======== */

#define PE_WRITE 0x80000000u
#define PE_EXEC 0x20000000u
#define PE_CODE 0x20u
#define PE_DATA 0x40u

static const char *const WINDOWS_OBJ[][3] = {
    { "rt.o", "shell", "rt.c" }, { "image.o", "shell", "image.c" }, { "main.o", "shell", "main.c" },
    { "stub.o", "shell", "stub" }, { "card.o", "shell", "card.c" }, { NULL, NULL, NULL },
};

typedef struct {
    uint64_t rva, size;
    char *obj, *sec;
} lld_section;

typedef struct {
    uint64_t rva;
    char *name;
} lld_symbol;

typedef struct {
    lld_section *secs;
    lld_symbol *syms;
    size_t nsecs, nsyms;
} lld_map;

static int hex_at(const char *s, size_t *i, uint64_t *v)
{
    size_t a = *i;
    *v = 0;
    while ((s[*i] >= '0' && s[*i] <= '9') || (s[*i] >= 'a' && s[*i] <= 'f'))
        *v = *v << 4 | (uint64_t)(s[*i] <= '9' ? s[*i] - '0' : s[*i] - 'a' + 10), (*i)++;
    return *i > a;
}

/* lld-link's -lldmap: input sections as (rva, size, object, section) and
   symbols as (rva, name). Columns: address, size, align, then the output
   section, an input section or a symbol, told apart by their indent: the
   regex ([0-9a-f]+) ([0-9a-f]+) +\d+ (\s*)(\S.*)$ of windows/pack.py. */
static lld_map read_lld_map(const char *path)
{
    buf m = { 0 };
    lld_map out = { 0 };
    load(&m, path);
    put1(&m, 0);
    char *t = (char *)m.b;
    size_t len = m.n - 1;
    for (size_t p = 0; p < len;) {
        char *e = memchr(t + p, '\n', len - p);
        size_t next = e ? (size_t)(e - t) + 1 : len;
        if (e)
            *e = 0;
        const char *l = t + p;
        size_t i = 0;
        uint64_t rva, size;
        p = next;
        if (!hex_at(l, &i, &rva) || l[i++] != ' ' || !hex_at(l, &i, &size) || l[i] != ' ')
            continue;
        while (l[i] == ' ')
            i++;
        size_t d = i;
        while (l[i] >= '0' && l[i] <= '9')
            i++;
        if (i == d || l[i++] != ' ')
            continue;
        size_t w = i;
        while (l[i] && isspace((unsigned char)l[i]))
            i++;
        if (!l[i])                  /* (\S.*): something after the indent */
            continue;
        size_t indent = i - w;
        const char *what = l + i;
        if (indent == 8) {
            /* (.*):\((.*)\)$: the object up to the last ":(", the section in
               the brackets, the line ending in ")". */
            size_t n = strlen(what);
            const char *colon = NULL;
            if (n && what[n - 1] == ')')
                for (const char *c = what; (c = strstr(c, ":(")) && c + 2 <= what + n - 1; c++)
                    colon = c;
            if (!colon)
                continue;
            const char *obj = what;
            for (const char *c = what; c < colon; c++)
                if (*c == '/')
                    obj = c + 1;
            if (!(out.nsecs & (out.nsecs + 1))
                && !(out.secs = realloc(out.secs, (2 * out.nsecs + 2) * sizeof *out.secs)))
                stop("out of memory");
            out.secs[out.nsecs++] = (lld_section){ rva, size, text("%.*s", (int)(colon - obj), obj),
                                                   text("%.*s", (int)(what + n - 1 - colon - 2), colon + 2) };
        } else if (indent == 16) {
            if (!(out.nsyms & (out.nsyms + 1))
                && !(out.syms = realloc(out.syms, (2 * out.nsyms + 2) * sizeof *out.syms)))
                stop("out of memory");
            out.syms[out.nsyms++] = (lld_symbol){ rva, text("%s", what) };
        }
    }
    free(m.b);
    return out;
}

static uint8_t *pe;             /* the linked file */
static size_t pe_n;

static uint64_t at_pe(uint64_t off, int bytes)
{
    uint64_t v = 0;
    if (off > pe_n || (uint64_t)bytes > pe_n - off)
        stop("the PE file is cut short");
    for (int i = bytes - 1; i >= 0; i--)
        v = v << 8 | pe[off + i];
    return v;
}

static void set_pe(uint64_t off, uint32_t v)
{
    at_pe(off, 4);
    store4(pe + off, v);
}

/* A C string's length with its NUL, at off. */
static uint64_t pe_cstr(uint64_t off)
{
    if (off >= pe_n || !memchr(pe + off, 0, pe_n - off))
        stop("the PE file is cut short");
    return strlen((const char *)pe + off) + 1;
}

typedef struct {
    uint64_t o;                 /* its header's offset */
    char name[9];
    uint32_t vsize, va, raw, ptr, chars;
} pe_sec;

/* A part's number for each byte of a span, 0 for none: label() and
   tally() of windows/pack.py. */
static void label(uint16_t *span, uint64_t len, int64_t at, uint64_t size, int what)
{
    for (int64_t i = at > 0 ? at : 0; i < at + (int64_t)size && i < (int64_t)len; i++)
        span[i] = (uint16_t)what;
}

static void span_tally(parts_tally *t, const parts_tally *names, const uint16_t *span, uint64_t len)
{
    for (uint64_t i = 0; i < len; i++)
        if (span[i])
            add_part(t, names->p[span[i] - 1].kind, names->p[span[i] - 1].label, 1);
        else
            add_part(t, "padding", "alignment", 1);
}

static int named(parts_tally *names, const char *kind, const char *label_)
{
    return part_of(names, kind, label_) + 1;
}

static uint64_t up(uint64_t n, uint64_t a)
{
    if (!a)
        stop("a file alignment of 0");
    return (n + a - 1) / a * a;
}

/* (rva, size) of every import table in .stub, labelled into body: the
   directory, then per DLL its lookup and address tables, its name, and its
   hint/name entries. */
static void label_imports(uint16_t *body, uint64_t len, uint64_t ptr, uint64_t va, uint64_t opt, int what)
{
#define OFF(rva) (ptr + (rva) - va)
    uint64_t rva = at_pe(opt + 112 + 8, 4), n = 0;     /* data directory 1 */
    for (;; n++) {
        uint64_t d = OFF(rva) + 20 * n;
        int any = 0;
        for (int i = 0; i < 20; i++)
            any |= (int)at_pe(d + (uint64_t)i, 1);
        if (!any)
            break;
        uint64_t ilt = at_pe(d, 4), name = at_pe(d + 12, 4), iat = at_pe(d + 16, 4), k = 0, e;
        while ((e = at_pe(OFF(ilt) + 8 * k, 8))) {
            if (!(e >> 63))
                label(body, len, (int64_t)(e - va), (2 + pe_cstr(OFF(e + 2)) + 1) / 2 * 2, what);
            k++;
        }
        label(body, len, (int64_t)(ilt - va), 8 * (k + 1), what);
        label(body, len, (int64_t)(iat - va), 8 * (k + 1), what);
        label(body, len, (int64_t)(name - va), pe_cstr(OFF(name)), what);
    }
    label(body, len, (int64_t)(rva - va), 20 * (n + 1), what);
#undef OFF
}

/* The resources of the master at path, laid at rva (icon.h's icon_rsrc,
   icon.py's rsrc()), its 16 pixel picture NAME-16.png beside NAME.png if
   there is one. */
static void exe_icon(buf *res, const char *path, uint32_t rva)
{
    buf file = { 0 };
    FILE *f = fopen(path, "rb");
    if (!f)
        stop("cannot read %s", path);
    fclose(f);
    slurp(&file, path);
    uint32_t w, w16;
    uint8_t *px, *drawn = 0;
    icon_buf made = { 0 };
    const char *why = icon_master(file.b, file.n, 0, &w, &px);
    size_t stem = strlen(path);
    if (!why && stem > 4 && !strcmp(path + stem - 4, ".png")) {
        char *beside = icon_alloc(stem + 4);
        sprintf(beside, "%.*s-16.png", (int)(stem - 4), path);
        if ((f = fopen(beside, "rb"))) {
            buf own = { 0 };
            fclose(f);
            slurp(&own, beside);
            if ((why = icon_master(own.b, own.n, 16, &w16, &drawn)))
                stop("%s: %s", beside, why);
            free(own.b);
        }
        free(beside);
    }
    if (!why)
        why = icon_rsrc(&made, px, w, drawn, rva), stbi_image_free(px);
    stbi_image_free(drawn);
    if (why)
        stop("%s: %s", path, why);
    put(res, made.b, made.n);
    free(made.b), free(file.b);
}

static int pack_windows(int argc, char **argv)
{
    const char *master = 0;
    if (argc == 5 && !strcmp(argv[3], "--icon"))
        master = argv[4], argc = 3;
    if (argc != 3)
        stop("usage: flop-pack windows LINKED.EXE LINKED.MAP OUT.EXE [--icon PNG]");
    const char *src = argv[0], *mapfile = argv[1], *out = argv[2];
    buf img = { 0 };
    load(&img, src);
    pe = img.b, pe_n = img.n;
    uint64_t hdr = at_pe(0x3C, 4);
    if (pe_n < 2 || memcmp(pe, "MZ", 2) || hdr > pe_n || pe_n - hdr < 6 || memcmp(pe + hdr, "PE\0\0\x64\x86", 6))
        stop("%s is not an x86-64 PE file", src);
    uint64_t nsec = at_pe(hdr + 6, 2), optsize = at_pe(hdr + 20, 2), opt = hdr + 24;
    if (at_pe(opt, 2) != 0x20B)
        stop("%s is not PE32+", src);
    uint64_t entry = at_pe(opt + 16, 4), salign = at_pe(opt + 32, 4), falign = at_pe(opt + 36, 4);
    uint64_t table = opt + optsize;
    pe_sec *secs = calloc(nsec + 1, sizeof *secs);
    if (!secs)
        stop("out of memory");
    for (uint64_t i = 0; i < nsec; i++) {
        pe_sec *s = &secs[i];
        s->o = table + 40 * i;
        at_pe(s->o, 8);
        memcpy(s->name, pe + s->o, 8);      /* its name, less the NULs that end it */
        s->vsize = (uint32_t)at_pe(s->o + 8, 4), s->va = (uint32_t)at_pe(s->o + 12, 4);
        s->raw = (uint32_t)at_pe(s->o + 16, 4), s->ptr = (uint32_t)at_pe(s->o + 20, 4);
        s->chars = (uint32_t)at_pe(s->o + 36, 4);
        if (s->raw && !s->vsize)
            stop("%s has %u bytes of raw data and no virtual size", s->name, s->raw);
        if (s->raw && (uint64_t)s->ptr + s->raw > pe_n)
            stop("%s runs past the end of the file", s->name);
        if (i && s->va < (uint64_t)secs[i - 1].va + secs[i - 1].vsize)
            stop("%s is not after the section before it", s->name);
    }
    if (nsec < 2)
        stop("no program before .stub");
    pe_sec *stub = &secs[nsec - 1];
    if (strcmp(stub->name, ".stub"))
        stop("the last section is %s, not .stub", stub->name);
    if (stub->raw < stub->vsize)
        stop(".stub is not all in the file");
    if (!(stub->va <= entry && entry < (uint64_t)stub->va + stub->vsize))
        stop("the entry point is outside .stub");
    uint64_t nprog = nsec - 1;

    /* The program: from its first section to its last byte with content. */
    uint64_t start = secs[0].va, end = start;
    int any = 0;
    for (uint64_t i = 0; i < nprog; i++)
        if (secs[i].raw) {
            uint64_t e = (uint64_t)secs[i].va + (secs[i].raw < secs[i].vsize ? secs[i].raw : secs[i].vsize);
            end = any && end > e ? end : e, any = 1;
        }
    if (end == start)
        stop("the program has no bytes to pack");
    uint64_t memn = end - start;
    uint8_t *mem = calloc(memn + 1, 1);
    if (!mem)
        stop("out of memory");
    for (uint64_t i = 0; i < nprog; i++) {
        pe_sec *s = &secs[i];
        uint64_t n = s->raw < s->vsize ? s->raw : s->vsize;
        if (n && (s->va < start || s->va - start + n > memn))
            stop("%s lies outside the program", s->name);
        if (n)
            memcpy(mem + (s->va - start), pe + s->ptr, n);
    }
    for (uint64_t i = 0; i < nsec; i++)
        if ((!strcmp(secs[i].name, ".sbss") || !strcmp(secs[i].name, ".stub")) && secs[i].va < end)
            stop("%s lies inside the program, which unpacking overwrites", secs[i].name);

    /* Everything the loader reads must stay in the file: in .stub. */
    uint64_t ndir = at_pe(opt + 108, 4);
    for (uint64_t d = 0; d < ndir; d++) {
        uint64_t rva = at_pe(opt + 112 + 8 * d, 4), size = at_pe(opt + 116 + 8 * d, 4);
        if (size && !(stub->va <= rva && rva + size <= (uint64_t)stub->va + stub->vsize))
            stop("data directory %llu is outside .stub", (unsigned long long)d);
    }

    lld_map lmap = read_lld_map(mapfile);
    uint64_t at = 0;
    int packed_syms = 0;
    for (size_t i = 0; i < lmap.nsyms; i++)
        if (!strcmp(lmap.syms[i].name, "packed"))
            at = lmap.syms[i].rva, packed_syms++;
    if (packed_syms != 1)
        stop("not one symbol `packed` in %s", mapfile);
    int64_t at_body = (int64_t)at - (int64_t)stub->va;

    /* Its code: the .text sections, which lld puts first, before .rdata. */
    uint64_t hi = 0, lowest = UINT64_MAX;
    int texts = 0;
    for (size_t i = 0; i < lmap.nsecs; i++) {
        lld_section *s = &lmap.secs[i];
        if (!(start <= s->rva && s->rva < end && s->size))
            continue;
        lowest = s->rva < lowest ? s->rva : lowest;
        if (!strncmp(s->sec, ".text", 5) && (!texts++ || s->rva + s->size > hi))
            hi = s->rva + s->size;
    }
    if (!texts)
        stop("the program has no code");
    int bad = lowest != start;
    for (size_t i = 0; i < lmap.nsecs; i++) {
        lld_section *s = &lmap.secs[i];
        if (start <= s->rva && s->rva < end && s->size && s->rva < hi && strncmp(s->sec, ".text", 5))
            bad = 1;
    }
    if (bad)
        stop("the program's code is not all at its start, before its data");
    buf stream = { 0 };
    uint32_t scratch = exe_member(&stream, mem, memn, 0, hi - start);
    int room = 0;
    for (uint64_t i = 0; i < nprog; i++)
        room |= secs[i].va <= end && end + scratch <= (uint64_t)secs[i].va + secs[i].vsize;
    if (!room)
        stop("no bss past the program's last byte holds its %s bytes of streams", commas(scratch));
    buf body = { 0 };
    put(&body, pe + stub->ptr, stub->vsize);
    int zero = 1;
    if (at_body >= 0 && body.n >= 28 && (uint64_t)at_body <= body.n - 28)
        for (int i = 0; i < 28; i++)
            zero &= !body.b[at_body + i];
    else
        zero = 0;
    if (!zero)
        stop("`packed` is not 28 zero bytes in .stub");
    bad = strcmp(secs[0].name, ".text");
    for (uint64_t i = 1; i < nprog; i++)
        bad |= !!(secs[i].chars & PE_EXEC);
    if (bad)
        stop("the program's code is not its first section, .text, alone");
    uint32_t h = fnv(stream.b, stream.n, FNV_SEED);
    uint32_t words[7] = { (uint32_t)start, (uint32_t)memn, (uint32_t)(stub->va + body.n), (uint32_t)stream.n, h,
                          scratch, secs[0].vsize };
    for (int i = 0; i < 7; i++)
        store4(body.b + at_body + 4 * i, words[i]);
    uint64_t stubsize = body.n;
    put(&body, stream.b, stream.n);
    buf res = { 0 };
    if (master) {
        if (ndir < 3)
            stop("no data directory 2, for the icon");
        while (body.n % 8)
            put1(&body, 0);
        exe_icon(&res, master, (uint32_t)(stub->va + body.n));
        set_pe(opt + 112 + 16, (uint32_t)(stub->va + body.n)), set_pe(opt + 116 + 16, (uint32_t)res.n);
        put(&body, res.b, res.n);
    }

    /* The headers as linked, less the DOS program, so that four section
       headers fit in one 512-byte block; then .stub alone. */
    uint64_t hdrsize = up(0x40 + table + 40 * nsec - hdr, falign);
    set_pe(opt + 60, (uint32_t)hdrsize);                  /* SizeOfHeaders */
    for (uint64_t i = 0; i < nprog; i++) {      /* data, the code too, until the stub has written it */
        pe_sec *s = &secs[i];
        uint32_t rw = s->va < end ? (s->chars & ~(PE_EXEC | PE_CODE)) | PE_DATA | PE_WRITE : s->chars;
        set_pe(s->o + 8, s->vsize), set_pe(s->o + 12, s->va), set_pe(s->o + 16, 0), set_pe(s->o + 20, 0);
        set_pe(s->o + 36, rw);
    }
    set_pe(stub->o + 8, (uint32_t)body.n), set_pe(stub->o + 12, stub->va);
    set_pe(stub->o + 16, (uint32_t)up(body.n, falign)), set_pe(stub->o + 20, (uint32_t)hdrsize);
    set_pe(opt + 56, (uint32_t)up(stub->va + body.n, salign));             /* SizeOfImage */
    /* SizeOfCode: the raw bytes of code sections, and only .stub has any now. */
    set_pe(opt + 4, stub->chars & PE_CODE ? (uint32_t)up(body.n, falign) : 0);
    buf file = { 0 };
    at_pe(table, (int)0), at_pe(hdr, 0);
    if (table + 40 * nsec > pe_n)
        stop("the PE file is cut short");
    put(&file, pe, 0x3C);
    put4(&file, 0x40);
    put(&file, pe + hdr, table + 40 * nsec - hdr);
    while (file.n < hdrsize)
        put1(&file, 0);
    put(&file, body.b, body.n);
    while (file.n % falign)
        put1(&file, 0);
    save(out, file.b, file.n);

    /* OUT.EXE.parts, all of it exact. */
    parts_tally names = { .n = 0 }, t = { .n = 0 };
    uint64_t va = stub->va;
    uint16_t *bodyl = calloc(stubsize + 1, sizeof *bodyl), *progl = calloc(memn + 1, sizeof *progl);
    if (!bodyl || !progl)
        stop("out of memory");
    label_imports(bodyl, stubsize, stub->ptr, va, opt, named(&names, "format", "imports"));
    for (size_t i = 0; i < lmap.nsecs; i++) {
        lld_section *s = &lmap.secs[i];
        if (va <= s->rva && s->rva < va + stubsize)
            label(bodyl, stubsize, (int64_t)(s->rva - va), s->size,
                  !strcmp(s->sec, ".stub") ? named(&names, "decoder", "decoder") : named(&names, "shell", "stub"));
    }
    /* stub() itself, up to the next symbol or the end of its input section. */
    uint64_t fn = 0, next = UINT64_MAX;
    int found = 0;
    for (size_t i = 0; i < lmap.nsyms && !found; i++)
        if (!strcmp(lmap.syms[i].name, "stub"))
            fn = lmap.syms[i].rva, found = 1;
    if (!found)
        stop("no symbol stub in %s", mapfile);
    for (size_t i = 0; i < lmap.nsecs; i++)
        if (lmap.secs[i].rva + lmap.secs[i].size > fn && lmap.secs[i].rva + lmap.secs[i].size < next)
            next = lmap.secs[i].rva + lmap.secs[i].size;
    for (size_t i = 0; i < lmap.nsyms; i++)
        if (lmap.syms[i].rva > fn && lmap.syms[i].rva < next)
            next = lmap.syms[i].rva;
    if (next == UINT64_MAX)
        stop("nothing follows stub in %s", mapfile);
    label(bodyl, stubsize, (int64_t)(fn - va), next - fn, named(&names, "shell", "stub"));
    for (size_t i = 0; i < lmap.nsecs; i++) {
        lld_section *s = &lmap.secs[i];
        if (start <= s->rva && s->rva < start + memn) {
            char *lab;
            const char *kind = obj_kind(WINDOWS_OBJ, s->obj, &lab);
            label(progl, memn, (int64_t)(s->rva - start), s->size, named(&names, kind, lab));
            free(lab);
        }
    }
    buf b = { 0 };
    line(&b, "# %s, written by floplib/windows/pack", out);
    line(&b, "%-9s format   headers", commas(hdrsize));
    span_tally(&t, &names, bodyl, stubsize);
    tally_lines(&b, &t, 0);
    free_tally(&t);
    line(&b, "%-9s packed   program, unpacked to %s bytes", commas(stream.n), commas(memn));
    span_tally(&t, &names, progl, memn);
    tally_lines(&b, &t, 1);
    free_tally(&t);
    if (res.n)
        line(&b, "%-9s data     icon", commas(res.n));
    line(&b, "%-9s padding  alignment", commas(file.n - hdrsize - stubsize - stream.n - res.n));
    char *parts_path = text("%s.parts", out);
    write_text(parts_path, &b);
    printf("%s: %zu bytes; program %llu bytes packed to %zu, stub with decoder and imports %llu", out, file.n,
           (unsigned long long)memn, stream.n, (unsigned long long)stubsize);
    printf(res.n ? ", icon %zu\n" : "\n", res.n);
    for (size_t i = 0; i < lmap.nsecs; i++)
        free(lmap.secs[i].obj), free(lmap.secs[i].sec);
    for (size_t i = 0; i < lmap.nsyms; i++)
        free(lmap.syms[i].name);
    free_tally(&names);
    free(lmap.secs), free(lmap.syms), free(parts_path), free(b.b), free(bodyl), free(progl), free(file.b);
    free(body.b), free(stream.b), free(res.b), free(mem), free(secs), free(img.b);
    return 0;
}
