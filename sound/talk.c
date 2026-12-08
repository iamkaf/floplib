/* sound/talk.c: the lines and the voices (talk.h). One Yapper voice says
   one line at a time; the rest wait, in turn, and a line that has waited
   ten seconds is dropped as stale. Yapper speaks at 44.1 kHz, the game
   at its FLOP_RATE: each tick takes the samples of Yapper's the tick's
   FLOP_SAMPLES need (at 48 kHz, 735 or 736 for 800) and draws the game's
   between them, in integers, so a replay is the same. */

#include "floplib.h"
#include "base/fix.h"
#include "sound/talk.h"
#include "yapper/yapper.h"

#define WAITING 3
#define STALE   600                    /* ticks a line may wait */
#define GAP     18                     /* ticks of quiet between lines */

struct tk_speaker tk_cast[TK_SPEAKERS];
int tk_ncast;
static yap_voice voice[TK_SPEAKERS];
static struct { const char *id, *text; uint8_t who, flags; uint16_t len; } line[TK_LINES];
static int nlines;
static const uint8_t *phrases;
static uint32_t nphrases;

static struct {                        /* the state: hashed, and new with tk_reset */
    yapper y;
    int16_t now;                       /* the line being said, or -1 */
    int16_t wait[WAITING];
    uint16_t waited[WAITING];
    uint8_t nwait, room;               /* room: tk_reset's plain */
    uint16_t after;                    /* ticks since the last line ended */
    int16_t shown;                     /* the line shown, or -1 */
    uint32_t acc;                      /* the resampler: how far between a and b, /FLOP_RATE */
    int32_t a, b;
} r;

/* ---------------------------------------------------------------- load */

static const uint8_t *rp, *rend;
static int bad;

static uint32_t take(int n)
{
    uint32_t v = 0;
    if (rend - rp < n) {
        bad = 1;
        return 0;
    }
    for (int i = 0; i < n; i++)
        v |= (uint32_t)*rp++ << (8 * i);
    return v;
}

static const char *str(void)
{
    const char *s = (const char *)rp;
    while (rp < rend && *rp)
        rp++;
    if (rp >= rend) {
        bad = 1;
        return "";
    }
    rp++;
    return s;
}

int tk_load(const uint8_t *p, uint32_t n)
{
    rp = p, rend = p + n, bad = 0;
    tk_ncast = (int)take(1);
    if (tk_ncast < 1 || tk_ncast > TK_SPEAKERS)
        return 1;
    for (int i = 0; i < tk_ncast; i++) {
        yap_voice *v = voice + i;
        tk_cast[i].id = str(), tk_cast[i].name = str(), tk_cast[i].role = str();
        tk_cast[i].rgb = take(1) << 16;
        tk_cast[i].rgb |= take(1) << 8;
        tk_cast[i].rgb |= take(1);
        v->pitch = (uint16_t)take(2);
        v->range = (uint8_t)take(1), v->pace = (uint8_t)take(1), v->tract = (uint8_t)take(1), v->oq = (uint8_t)take(1);
        v->tilt = (uint8_t)take(1), v->breath = (uint8_t)take(1), v->flutter = (uint8_t)take(1), v->tremor = (uint8_t)take(1);
        v->volume = (uint8_t)take(1);
        v->b1 = (uint16_t)take(2);
        v->soft = (uint8_t)take(1), v->style = (uint8_t)take(1), v->pause = (uint8_t)take(1), v->radio = (uint8_t)take(1);
    }
    nlines = (int)take(2);
    if (bad || nlines > TK_LINES)
        return 1;
    for (int i = 0; i < nlines; i++) {
        const char *t;
        uint32_t len = 0;
        line[i].id = str();
        line[i].who = (uint8_t)take(1), line[i].flags = (uint8_t)take(1);
        line[i].text = t = str();
        while (t[len])
            len++;
        line[i].len = (uint16_t)(len > YAP_TEXT ? YAP_TEXT : len);
        if (line[i].who >= tk_ncast)
            return 1;
    }
    nphrases = take(4);
    if (bad || (uint32_t)(rend - rp) < nphrases)
        return 1;
    phrases = nphrases ? rp : 0;
    return 0;
}

/* ---------------------------------------------------------------- lines */

static int same(const char *a, const char *b)
{
    while (*a && *a == *b)
        a++, b++;
    return *a == *b;
}

static int find(const char *id)
{
    for (int i = 0; i < nlines; i++)
        if (same(line[i].id, id))
            return i;
    return -1;
}

int tk_has(const char *id) { return find(id) >= 0; }

void tk_reset(int plain)
{
    uint8_t *p = (uint8_t *)&r;
    for (uint32_t i = 0; i < sizeof r; i++)
        p[i] = 0;
    yap_reset(&r.y);
    if (phrases)
        yap_phrases(&r.y, phrases, nphrases);
    r.now = r.shown = -1;
    r.room = (uint8_t)plain;
    r.after = GAP;
}

static void start(int i)
{
    yap_voice v;

    __builtin_memcpy(&v, voice + line[i].who, sizeof v);   /* its padding too: the state is hashed */
    if (r.room)
        v.radio = 0;
    yap_say(&r.y, &v, line[i].text, line[i].len);
    r.now = r.shown = (int16_t)i;
    r.after = 0;
}

static int queue(int i, int first)
{
    if (i < 0 || i == r.now)
        return 0;
    for (int k = 0; k < r.nwait; k++)
        if (r.wait[k] == i)
            return 0;
    if (first) {
        if (r.nwait == WAITING)
            r.nwait--;
        for (int k = r.nwait; k > 0; k--)
            r.wait[k] = r.wait[k - 1], r.waited[k] = r.waited[k - 1];
        r.wait[0] = (int16_t)i, r.waited[0] = 0, r.nwait++;
        return 1;
    }
    if (r.nwait == WAITING)
        return 0;
    r.wait[r.nwait] = (int16_t)i, r.waited[r.nwait++] = 0;
    return 1;
}

int tk_say(const char *id) { return queue(find(id), 0); }

int tk_say_now(const char *id)
{
    int i = find(id);
    if (i < 0)
        return 0;
    if (r.now >= 0)
        yap_hush(&r.y);
    return queue(i, 1);
}

int tk_say_n(const char *id, uint32_t n)
{
    char s[48];
    int k = 0, count = 0;

    while (id[k] && k < 40)
        s[k] = id[k], k++;
    s[k++] = '.';
    for (count = 0; count < 9; count++) {   /* how many there are: id.1 .. id.9 */
        s[k] = (char)('1' + count), s[k + 1] = 0;
        if (find(s) < 0)
            break;
    }
    if (!count)
        return 0;
    s[k] = (char)('1' + (n ? (n - 1) % (uint32_t)count : 0)), s[k + 1] = 0;
    return tk_say(s);
}

int tk_busy(void) { return r.now >= 0 || r.nwait > 0; }

void tk_tick(void)
{
    if (r.now >= 0 && !yap_busy(&r.y))
        r.now = -1;
    if (r.now < 0 && r.after < 0xffff)
        r.after++;
    for (int k = 0; k < r.nwait; k++)  /* stale lines go */
        if (++r.waited[k] > STALE) {
            for (int j = k; j < r.nwait - 1; j++)
                r.wait[j] = r.wait[j + 1], r.waited[j] = r.waited[j + 1];
            r.nwait--, k--;
        }
    if (r.now < 0 && r.nwait && r.after >= GAP) {
        int i = r.wait[0];
        for (int j = 0; j < r.nwait - 1; j++)
            r.wait[j] = r.wait[j + 1], r.waited[j] = r.waited[j + 1];
        r.nwait--;
        start(i);
    }
}

void tk_render(int32_t *mono, int n)
{
    static int16_t in[1024];
    uint32_t need = (uint32_t)(((uint64_t)r.acc + (uint64_t)n * YAP_RATE) / FLOP_RATE), k = 0;

    if (r.now < 0 && !r.a && !r.b && !yap_busy(&r.y)) {
        r.acc = (uint32_t)(((uint64_t)r.acc + (uint64_t)n * YAP_RATE) % FLOP_RATE);
        return;
    }
    if (need > sizeof in / sizeof *in)
        need = sizeof in / sizeof *in;
    yap_render(&r.y, in, need);
    for (int i = 0; i < n; i++) {
        mono[i] += r.a + (int32_t)((i64)(r.b - r.a) * r.acc / FLOP_RATE);
        r.acc += YAP_RATE;
        while (r.acc >= FLOP_RATE) {
            r.acc -= FLOP_RATE;
            r.a = r.b;
            r.b = k < need ? in[k++] : 0;
        }
    }
}

int tk_showing(const char **text, int *reached, int *after)
{
    if (r.shown < 0)
        return -1;
    *text = line[r.shown].text;
    *reached = r.now >= 0 ? (int)yap_reached(&r.y) : line[r.shown].len;
    *after = r.now >= 0 ? 0 : r.after;
    return line[r.shown].who;
}

uint32_t tk_hash(void)
{
    const uint8_t *p = (const uint8_t *)&r;
    uint32_t h = 0x811c9dc5u;

    for (uint32_t i = 0; i < sizeof r; i++) {
        if (i >= __builtin_offsetof(yapper, table) && i < __builtin_offsetof(yapper, table) + sizeof(void *))
            continue;                  /* where the phrase table is in memory: not the state */
        h = (h ^ p[i]) * 0x01000193u;
    }
    return h;
}
