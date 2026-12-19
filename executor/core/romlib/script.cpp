/* Copyright 1991 by Abacus Research and
 * Development, Inc.  All rights reserved.
 */

/* Forward declarations in ScriptMgr.h (DO NOT DELETE THIS LINE) */

#include <base/common.h>
#include <QuickDraw.h>
#include <IntlUtil.h>
#include <ScriptMgr.h>
#include <MemoryMgr.h>
#include <ToolboxUtil.h>
#include <OSUtil.h>
#include <ResourceMgr.h>
#include <FontMgr.h>
#include <ToolboxEvent.h>

#include <rsys/hook.h>
#include <quickdraw/quick.h>
#include <quickdraw/cquick.h>
#include <rsys/osutil.h>
#include <osevent/osevent.h>
#include <print/print.h>
#include <sane/floatconv.h>
#include <util/string.h>
#include <mman/mman.h>

#include <ctype.h>
#include <optional>
#include <string>
#include <vector>

using namespace Executor;

/* MacPhoenix: the Script Manager's variables (Inside Macintosh: Text
 * 6-54..6-58), one Roman script. The settable ones keep what they are set
 * to; AppleScript, turning a date into text, sets smIntlForce around its
 * call and gave up (error -1) when that failed. Starting values are
 * Roman's (status: guess for smVersion and smCharPortion). */
namespace
{
enum
{
    smKeySwapV = 28, smGenFlagsV = 30, smOverrideV = 32, smCharPortionV = 34,
    smDoubleByteV = 36, smRegionCodeV = 40, smKeyDisableStateV = 42,
    kScriptVars = 44,
};

LONGINT script_vars[kScriptVars / 2] = {};
bool script_vars_ready = false;

LONGINT &script_var(INTEGER verb)
{
    if(!script_vars_ready)
    {
        script_vars_ready = true;
        /* 8.x: the System's version (8.6: $0860) */
        script_vars[smVersion / 2] = system_version >= 0x800 ? system_version : 0x0750;
        script_vars[smEnabled / 2] = 1;
        script_vars[smCharPortionV / 2] = 0x0333;
        script_vars[smRegionCodeV / 2] = 0; /* verUS */
    }
    return script_vars[verb / 2];
}

/* What SetScriptManagerVariable may change; the rest describe the
   installed scripts. */
bool script_var_settable(INTEGER verb)
{
    switch(verb)
    {
        case smFontForce: case smIntlForce: case smForced: case smDefault:
        case smSysScript: case smAppScript: case smKeyScript: case smSysRef:
        case smKeyCache: case smKeySwapV: case smGenFlagsV: case smOverrideV:
        case smCharPortionV: case smRegionCodeV: case smKeyDisableStateV:
            return true;
        default:
            return false;
    }
}
}

LONGINT Executor::C_GetScriptManagerVariable(INTEGER verb)
{
    if(verb == smKCHRCache)
        return US_TO_SYN68K(ROMlib_kchr_ptr());
    if(verb < 0 || verb >= kScriptVars || (verb & 1))
    {
        warning_unexpected("unhandled selector `%d'", verb);
        return 0;
    }
    return script_var(verb);
}

OSErr Executor::C_SetScriptManagerVariable(INTEGER verb, LONGINT param)
{
    if(verb < 0 || verb >= kScriptVars || (verb & 1) || !script_var_settable(verb))
        return smVerbNotFound;
    script_var(verb) = param;
    return noErr;
}

/* MacPhoenix: Roman, the only script installed. The resource IDs come
   from its 'itlb' (ItlbRecord: itlbNumber, itlbDate, itlbSort, itlbFlags,
   itlbToken, itlbEncoding, itlbLang, itlbNumRep.b, itlbDateRep.b,
   itlbKeys, itlbIcon); the rest are Roman's values from Inside Macintosh:
   Text (status: guess where marked). Verbs past smScriptName use System
   7's Script.h names. */
LONGINT Executor::C_GetScriptVariable(INTEGER script, INTEGER verb)
{
    /* MacPhoenix: the system and current script are Roman; Apple's
       Standard File asks with smSystemScript (-1). */
    if(script == smSystemScript || script == -2 /* smCurrentScript */)
        script = smRoman;
    if(script != smRoman)
        return 0;
    auto itlb = [](int offset, bool byte = false) -> LONGINT {
        Handle h = GetResource("itlb"_4, smRoman);
        /* Empty when the caller has SetResLoad(false) (the Keyboard
           control panel) or it was purged. */
        if(h && !*h)
            LoadResource(h);
        if(!h || !*h)
            return 0;
        return byte ? *(uint8_t *)(*h + offset) : (LONGINT) * (GUEST<INTEGER> *)(*h + offset);
    };
    auto itlb_extended = []() {
        Handle h = GetResource("itlb"_4, smRoman);
        if(h && !*h)
            LoadResource(h);
        return h && *h && GetHandleSize(h) >= 50;
    };
    switch(verb)
    {
        case smScriptVersion:
            return 0x0710; /* status: guess */
        case smScriptEnabled:
            return 0xFF; /* the script record's scriptValid byte */
        case smScriptRight: /* left to right */
        case smScriptJust:
        case smScriptRedraw:
        case smScriptMunged:
            return 0;
        case smScriptSysFond:
            return LM(SysFontFam);
        case smScriptAppFond:
            return LM(ApFontID);
        case smScriptNumber: /* the 'itlb' itself */
            return smRoman;
        case smScriptDate:
            return itlb(2);
        case smScriptSort:
            return itlb(4);
        case 22: /* smScriptFlags */
            return itlb(6);
        case 24: /* smScriptToken */
            return itlb(8);
        case 26: /* smScriptEncoding */
            return itlb(10);
        case 28: /* smScriptLang */
            return itlb(12);
        case 30: /* smScriptNumDate: numRep high byte, dateRep low */
            return itlb(14, true) << 8 | itlb(15, true);
        case smScriptKeys:
            return itlb(16);
        case smScriptIcon:
            return itlb(18);
        /* font and size: family in the high word (Script.h numbers these
           78..92; Apple's Standard File sets its dialog's font from
           smScriptSysFondSize, 84), from the extended 'itlb' (itlbMonoFond
           and on, 24..49) when it has them */
        case smScriptMonoFondSize: /* Monaco 9 */
            return itlb_extended() ? itlb(24) << 16 | itlb(26) : 4L << 16 | 9;
        case smScriptPrefFondSize: /* Geneva 12 */
            return itlb_extended() ? itlb(28) << 16 | itlb(30) : 3L << 16 | 12;
        case smScriptSmallFondSize: /* Geneva 9 */
            return itlb_extended() ? itlb(32) << 16 | itlb(34) : 3L << 16 | 9;
        case smScriptSysFondSize: /* the system font, Chicago or Charcoal 12 */
            return (LONGINT)LM(SysFontFam) << 16 | LM(SysFontSiz);
        case smScriptAppFondSize: /* Geneva 12 */
            return itlb_extended() ? itlb(40) << 16 | itlb(42) : (LONGINT)LM(ApFontID) << 16 | 12;
        case smScriptHelpFondSize: /* Geneva 9 */
            return itlb_extended() ? itlb(44) << 16 | itlb(46) : 3L << 16 | 9;
        case smScriptValidStyles: /* all of them */
            return itlb_extended() ? itlb(48, true) : 0x7F;
        case smScriptAliasStyle:
            return itlb_extended() ? itlb(49, true) : 0;
        default:
            warning_unexpected("unhandled selector `%d'", verb);
            return 0;
    }
}

OSErr Executor::C_SetScriptVariable(INTEGER script, INTEGER verb, LONGINT param)
{
    warning_unimplemented("");
    return smVerbNotFound;
}

INTEGER Executor::C_FontToScript(INTEGER fontnum)
{
    warning_unimplemented("");
    return 0;
}

/*
 * butchered Transliterate provided for Excel 3.0
 */

static char upper(char);
static char lower(char);

#define LOWERTOUPPEROFFSET 'A' - 'a'
static char upper(char ch)
{
    if(ch >= 'a' && ch <= 'z')
#if 1
        return ch + LOWERTOUPPEROFFSET;
#else /* 0 */
        return ch & ~0x20;
#endif /* 0 */
    else
        return ch;
}

#define UPPERTOLOWEROFFSET ('a' - 'A')
static char lower(char ch)
{
    if(ch >= 'A' && ch <= 'Z')
#if 1
        return ch + UPPERTOLOWEROFFSET;
#else /* 0 */
        return ch | 0x20;
#endif /* 0 */
    else
        return ch;
}

INTEGER Executor::C_Transliterate(Handle srch, Handle dsth, INTEGER target,
                                  LONGINT srcmask)
{
    char *sp, *dp, *ep;

    sp = (char *)*srch;
    dp = (char *)*dsth;
    ep = sp + GetHandleSize(srch);
    if(target & smTransLower)
    {
        if(target & smTransUpper)
            /*-->*/ return -1;
        while(sp < ep)
            *dp++ = lower(*sp++);
    }
    else if(target & smTransUpper)
    {
        while(sp < ep)
            *dp++ = upper(*sp++);
    }
    else
    {
        while(sp < ep)
            *dp++ = *sp++;
    }
    return 0;
}

/*
 * NOTE: These are all recent additions, made just before 1.2.2 was frozen.
 *	 They haven't been tested much, if at all.  In addition, much of
 *	 the code below just tries to return something "reasonable", although
 *	 not necessarily correct!
 */

INTEGER Executor::C_FontScript()
{
    warning_unimplemented("");
    return smRoman;
}

INTEGER Executor::C_IntlScript()
{
    warning_unimplemented("");
    return smRoman;
}

/* MacPhoenix. A key event with Command down whose character is test,
   either as typed or as the key gives it with Command released (so
   Command-Shift-period still matches '.'). */
Boolean Executor::C_IsCmdChar(const EventRecord *event, INTEGER test)
{
    if((event->what != keyDown && event->what != autoKey)
       || !(event->modifiers & cmdKey))
        return false;
    if((event->message & charCodeMask) == (uint8_t)test)
        return true;
    GUEST<uint32_t> state = 0;
    uint16_t code = ((event->message & keyCodeMask) >> 8)
        | (event->modifiers & 0xFF00 & ~cmdKey);
    uint32_t chars = KeyTranslate(ROMlib_kchr_ptr(), code, &state);
    return (chars & 0xFF) == (uint8_t)test || ((chars >> 16) & 0xFF) == (uint8_t)test;
}

void Executor::C_KeyScript(INTEGER scriptcode)
{
    warning_unimplemented("");
}

/* MacPhoenix: ScriptUtil -82, which Apple's Standard File makes right
   before KeyScript when it sets up its dialog (ScriptMgr.yaml). */
void Executor::C_SetKeyScriptState(INTEGER verb, Ptr param)
{
    (void)verb, (void)param;
}

INTEGER Executor::C_CharType(Ptr textbufp, INTEGER offset)
{
    INTEGER retval;
    unsigned char c;
    ROMlib_hook(script_notsupported);

    retval = 0;
    c = textbufp[offset];
    if(!isalpha(c))
    {
        retval |= smCharPunct;
        if(isspace(c))
            retval |= smPunctBlank;
        else if(isdigit(c))
            retval |= smPunctNumber;
        else if(ispunct(c))
            retval |= smPunctSymbol;
    }
    else
    {
        retval |= smCharAscii;
        if(islower(c))
            retval |= smCharLower;
        else
            retval |= smCharUpper;
    }
    retval |= smCharLeft;
    retval |= smChar1byte;

    return retval;
}

void Executor::C_MeasureJust(Ptr textbufp, int16_t length, int16_t slop,
                             Ptr charlocs)
{
    if(slop)
        warning_unimplemented("slop = %d", slop);
    MeasureText(length, textbufp, charlocs);
}

void Executor::C_MeasureJustified(Ptr text, int32_t length, Fixed slop,
                              Ptr charLocs, JustStyleCode run_pos, Point numer,
                              Point denom)
{
    GUEST<Point> numerx, denomx;

    warning_unimplemented("slop = %d, run_pos = %d", slop, run_pos);

    numerx.v = numer.v;
    numerx.h = numer.h;
    denomx.v = denom.v;
    denomx.h = denom.h;

    xStdTxMeas(length, (uint8_t *)text, &numerx, &denomx,
               nullptr, (GUEST<int16_t> *)charLocs);
}

Boolean Executor::C_ParseTable(CharByteTable table)
{
    memset(table, 0, sizeof(CharByteTable));
    return true;
}

Boolean Executor::C_FillParseTable(CharByteTable table, ScriptCode script)
{
    /* ### should we even look at `script' */
    memset(table, 0, sizeof(CharByteTable));
    return true;
}

INTEGER Executor::C_CharacterByteType(Ptr textBuf, INTEGER textOffset,
                                      ScriptCode script)
{
    warning_unimplemented("");
    /* Single-byte character */
    return 0;
}

INTEGER Executor::C_CharacterType(Ptr textbufp, INTEGER offset,
                                  ScriptCode script)
{
    warning_unimplemented("");
    return CharType(textbufp, offset);
}

INTEGER Executor::C_TransliterateText(Handle srch, Handle dsth, INTEGER target,
                                      LONGINT srcmask, ScriptCode script)
{
    warning_unimplemented("");
    return Transliterate(srch, dsth, target, srcmask);
}

INTEGER Executor::C_Pixel2Char(Ptr textbufp, INTEGER len, INTEGER slop,
                               INTEGER pixwidth, Boolean *leftsidep)
{
    Point num, den;
    INTEGER retval;

    warning_unimplemented("poorly implemented");

    num.h = 1;
    num.v = 1;
    den.h = 1;
    den.v = 1;
    retval = C_PixelToChar(textbufp, len, slop << 16, pixwidth << 16, leftsidep,
                           0, 0, num, den);
    return retval;
}

INTEGER Executor::C_Char2Pixel(Ptr textbufp, INTEGER len, INTEGER slop,
                               INTEGER offset, SignedByte dir)
{
    INTEGER retval;
    Point num, den;

    warning_unimplemented("poorly implemented");

    num.h = 1;
    num.v = 1;
    den.h = 1;
    den.v = 1;

    retval = C_CharToPixel(textbufp, len, slop << 16, offset, dir, 0,
                           num, den);
    return retval;
}

void Executor::C_FindWord(Ptr textbufp, INTEGER length, INTEGER offset,
                          Boolean leftside, Ptr breaks, GUEST<INTEGER> *offsets)
{
    INTEGER start, stop;
    bool chasing_spaces_p;
    ROMlib_hook(script_notsupported);

    if(!leftside)
        --offset;
    if(offset < 0)
        offset = 0;

    chasing_spaces_p = isspace(textbufp[offset]);
    for(start = offset;
        start > 0 && !isspace(textbufp[start - 1]) == !chasing_spaces_p;
        --start)
        ;

    for(stop = offset;
        stop < length && !isspace(textbufp[stop]) == !chasing_spaces_p;
        ++stop)
        ;

    offsets[0] = start;
    offsets[1] = stop;
    offsets[2] = 0; /* Testing on Brute shows we should zero this memory */
    offsets[3] = 0;
    offsets[4] = 0;
    offsets[5] = 0;
    warning_unimplemented("poorly implemented");
}

void Executor::C_HiliteText(Ptr textbufp, INTEGER firstoffset,
                            INTEGER secondoffset, GUEST<INTEGER> *offsets)
{
    ROMlib_hook(script_notsupported);
    offsets[0] = firstoffset;
    offsets[1] = secondoffset;
    offsets[2] = 0;
    offsets[3] = 0;
    offsets[4] = 0;
    offsets[5] = 0;
}

static int16_t
count_spaces(Ptr textbufp, int16_t length)
{
    int16_t retval;

    retval = 0;
    while(length-- > 0)
        if(*textbufp++ == ' ')
            ++retval;

    return retval;
}

void Executor::C_DrawJust(Ptr textbufp, int16_t length, int16_t slop)
{
    GUEST<Fixed> save_sp_extra_x;
    int n_spaces;

    save_sp_extra_x = PORT_SP_EXTRA(qdGlobals().thePort);
    n_spaces = count_spaces(textbufp, length);
    if(n_spaces)
    {
        Fixed extra;

        extra = save_sp_extra_x + FixRatio(slop, n_spaces);
        PORT_SP_EXTRA(qdGlobals().thePort) = extra;
    }
    DrawText(textbufp, 0, length);
    PORT_SP_EXTRA(qdGlobals().thePort) = save_sp_extra_x;
}

/* ── StringToDate / StringToTime (Inside Macintosh: Text 5-72..5-80) ────
 * MacPhoenix. Dates as people and AppleScript write them: month and weekday
 * names from 'itl1' (English if it has none; a unique prefix of three or
 * more letters will do), numbers in 'itl0's date order, any of / - . , and
 * spaces between. Times as h:mm[:ss] with an optional AM/PM ('itl0's
 * strings or am/pm). The results go into the LongDateRec; the status bits
 * are Apple's (fatal ones have the high bit). Each reports the text on
 * either side of its part as leftOverChars: AppleScript runs both over a
 * date literal and takes a time with nothing left over as today's. */
namespace
{
enum
{
    longDateFound = 1,
    leftOverChars = 2,
    dateTimeNotFound = 0x8400,
    dateTimeInvalid = 0x8800,
};

struct DateToken
{
    enum Kind { Number, Word, Colon } kind;
    int value;          /* Number */
    std::string word;   /* Word, lower case */
    int start, end;     /* offsets in the text */
};

std::vector<DateToken> date_tokens(const char *text, int length)
{
    std::vector<DateToken> tokens;
    for(int i = 0; i < length;)
    {
        unsigned char c = text[i];
        if(isdigit(c))
        {
            DateToken t{ DateToken::Number, 0, {}, i, i };
            while(i < length && isdigit((unsigned char)text[i]))
                t.value = t.value * 10 + (text[i++] - '0');
            t.end = i;
            tokens.push_back(t);
        }
        else if(isalpha(c))
        {
            DateToken t{ DateToken::Word, 0, {}, i, i };
            while(i < length && (isalpha((unsigned char)text[i]) || text[i] == '.'))
            {
                if(text[i] != '.')
                    t.word += (char)tolower((unsigned char)text[i]);
                ++i;
            }
            t.end = i;
            tokens.push_back(t);
        }
        else if(c == ':')
        {
            tokens.push_back({ DateToken::Colon, 0, {}, i, i + 1 });
            ++i;
        }
        else
            ++i; /* separators: / - . , space */
    }
    return tokens;
}

std::string lower_pstring(ConstStringPtr p)
{
    std::string s((const char *)p + 1, p[0]);
    for(char &c : s)
        c = (char)tolower((unsigned char)c);
    return s;
}

/* 1..12 for a month name or its abbreviation, 0 if the word isn't one. */
int month_named(const std::string &w)
{
    static const char *const english[12] = {
        "january", "february", "march", "april", "may", "june", "july",
        "august", "september", "october", "november", "december"
    };
    if(w.size() < 3)
        return 0;
    Handle h = GetIntlResource(1);
    for(int m = 0; m < 12; m++)
    {
        std::string name = h ? lower_pstring(((Intl1Ptr)*h)->months[m]) : english[m];
        if(name.compare(0, w.size(), w) == 0 || std::string(english[m]).compare(0, w.size(), w) == 0)
            return m + 1;
    }
    return 0;
}

bool weekday_named(const std::string &w)
{
    static const char *const english[7] = {
        "sunday", "monday", "tuesday", "wednesday", "thursday", "friday", "saturday"
    };
    if(w.size() < 3)
        return false;
    Handle h = GetIntlResource(1);
    for(int d = 0; d < 7; d++)
    {
        std::string name = h ? lower_pstring(((Intl1Ptr)*h)->days[d]) : english[d];
        if(name.compare(0, w.size(), w) == 0 || std::string(english[d]).compare(0, w.size(), w) == 0)
            return true;
    }
    return false;
}

int full_year(int year, int digits)
{
    if(digits > 2)
        return year;
    /* Two digits: the century that puts it nearest today. */
    GUEST<ULONGINT> now;
    GetDateTime(&now);
    DateTimeRec today;
    SecondsToDate(now, &today);
    int century = today.year / 100 * 100;
    int y = century + year;
    if(y > today.year + 50)
        y -= 100;
    else if(y < today.year - 50)
        y += 100;
    return y;
}

/* The 'itl0' AM and PM strings, lower case; am and pm if it has none. */
void meridian_strings(std::string &morn, std::string &eve)
{
    morn = "am";
    eve = "pm";
    if(Handle h = GetIntlResource(0))
    {
        Intl0Ptr i0 = (Intl0Ptr)*h;
        std::string m((const char *)&i0->mornStr, 4), e((const char *)&i0->eveStr, 4);
        morn.clear();
        eve.clear();
        for(char c : m)
            if(c && c != ' ')
                morn += (char)tolower((unsigned char)c);
        for(char c : e)
            if(c && c != ' ')
                eve += (char)tolower((unsigned char)c);
        if(morn.empty())
            morn = "am";
        if(eve.empty())
            eve = "pm";
    }
}

/* The time in the tokens, h:mm[:ss] with an optional AM/PM: token indices
 * [first, last] and the hour, minute and second. False if there is none. */
struct TimeSpan
{
    size_t first, last;
    int hour, minute, second;
};

bool find_time(const std::vector<DateToken> &tokens, TimeSpan &ts)
{
    for(size_t i = 0; i + 2 < tokens.size(); i++)
    {
        if(tokens[i].kind != DateToken::Number || tokens[i + 1].kind != DateToken::Colon
           || tokens[i + 2].kind != DateToken::Number)
            continue;
        ts.first = i;
        ts.last = i + 2;
        ts.hour = tokens[i].value;
        ts.minute = tokens[i + 2].value;
        ts.second = 0;
        size_t next = i + 3;
        if(next + 1 < tokens.size() && tokens[next].kind == DateToken::Colon
           && tokens[next + 1].kind == DateToken::Number)
        {
            ts.second = tokens[next + 1].value;
            ts.last = next + 1;
            next += 2;
        }
        if(next < tokens.size() && tokens[next].kind == DateToken::Word)
        {
            std::string morn, eve;
            meridian_strings(morn, eve);
            const std::string &w = tokens[next].word;
            if(w == morn || w == "am")
            {
                if(ts.hour == 12)
                    ts.hour = 0;
                ts.last = next;
            }
            else if(w == eve || w == "pm")
            {
                if(ts.hour < 12)
                    ts.hour += 12;
                ts.last = next;
            }
        }
        return true;
    }
    return false;
}

/* Apple's leftOverChars: the text has something besides the part parsed
 * (offsets [from, to)) and the separators around it, on either side. */
int left_over(const char *text, int length, int from, int to)
{
    for(int i = 0; i < length; i++)
        if(i < from || i >= to)
            if(!isspace((unsigned char)text[i]) && text[i] != ',')
                return leftOverChars;
    return 0;
}
}

String2DateStatus Executor::C_StringToDate(
    Ptr textp, int32_t length, DateCachePtr cache,
    GUEST<int32_t> *length_used_ret, LongDatePtr date_time)
{
    const char *text = (const char *)textp;
    std::vector<DateToken> tokens = date_tokens(text, length);
    /* A time anywhere in the text is skipped over, not the date's. */
    TimeSpan ts;
    bool have_time = find_time(tokens, ts);
    int month = 0, used = 0, from = -1;
    std::vector<const DateToken *> numbers;
    for(size_t i = 0; i < tokens.size(); i++)
    {
        const DateToken &t = tokens[i];
        if(have_time && i >= ts.first && i <= ts.last)
        {
            if(from >= 0 && i == ts.first)
                break; /* the date ends at the time */
            continue;
        }
        if(t.kind == DateToken::Colon)
            break;
        if(t.kind == DateToken::Number)
        {
            if(numbers.size() == 3)
                break;
            numbers.push_back(&t);
        }
        else if(int m = month_named(t.word))
        {
            if(month)
                break;
            month = m;
        }
        else if(!weekday_named(t.word))
            break; /* something else: not the date */
        if(from < 0)
            from = t.start;
        used = t.end;
    }

    int day = 0, year = 0, year_digits = 4;
    bool have_year = false;
    auto digits = [](const DateToken *t) { return t->end - t->start; };
    if(month)
    {
        /* Named month: the day is the number that can be one. */
        for(const DateToken *t : numbers)
            if(!day && t->value >= 1 && t->value <= 31 && digits(t) <= 2 && numbers.size() > 1)
                day = t->value;
            else if(!have_year)
                year = t->value, year_digits = digits(t), have_year = true;
        if(numbers.size() == 1)
            day = numbers[0]->value, have_year = false;
    }
    else if(numbers.size() >= 2)
    {
        int order = mdy;
        if(Handle h = GetIntlResource(0))
            order = ((Intl0Ptr)*h)->dateOrder;
        const DateToken *a = numbers[0], *b = numbers[1];
        const DateToken *c = numbers.size() > 2 ? numbers[2] : nullptr;
        const DateToken *y = nullptr;
        switch(order)
        {
            case dmy: day = a->value; month = b->value; y = c; break;
            case ymd:
                if(c) { y = a; month = b->value; day = c->value; }
                else { month = a->value; day = b->value; }
                break;
            default: month = a->value; day = b->value; y = c; break;
        }
        if(y)
            year = y->value, year_digits = digits(y), have_year = true;
    }
    else
    {
        *length_used_ret = 0;
        return (String2DateStatus)dateTimeNotFound;
    }

    if(!have_year)
    {
        GUEST<ULONGINT> now;
        GetDateTime(&now);
        DateTimeRec today;
        SecondsToDate(now, &today);
        year = today.year;
    }
    else
        year = full_year(year, year_digits);

    *length_used_ret = used;
    if(month < 1 || month > 12 || day < 1 || day > 31)
        return (String2DateStatus)dateTimeInvalid;
    date_time->year = year;
    date_time->month = month;
    date_time->day = day;
    return (String2DateStatus)(longDateFound | left_over(text, length, from, used));
}

String2DateStatus Executor::C_StringToTime(
    Ptr textp, LONGINT len, Ptr cachep, GUEST<LONGINT> *lenusedp,
    GUEST<Ptr> *datetimep)
{
    const char *text = (const char *)textp;
    LongDatePtr date_time = (LongDatePtr)datetimep; /* a LongDateRec, as for StringToDate */
    std::vector<DateToken> tokens = date_tokens(text, len);
    TimeSpan ts;
    if(!find_time(tokens, ts))
    {
        *lenusedp = 0;
        return (String2DateStatus)dateTimeNotFound;
    }
    int used = tokens[ts.last].end;
    *lenusedp = used;
    if(ts.hour > 23 || ts.minute > 59 || ts.second > 59)
        return (String2DateStatus)dateTimeInvalid;
    date_time->hour = ts.hour;
    date_time->minute = ts.minute;
    date_time->second = ts.second;
    /* A date before or after the time is left over for StringToDate;
     * AppleScript takes a time with nothing left over as today's. */
    return (String2DateStatus)(longDateFound | left_over(text, len, tokens[ts.first].start, used));
}

StyledLineBreakCode Executor::C_StyledLineBreak(
    Ptr textp, int32_t length, int32_t text_start, int32_t text_end,
    int32_t flags, GUEST<Fixed> *text_width_fp, GUEST<int32_t> *text_offset)
{
    char *text = (char *)textp;
    /* the index into `text' that began the last word, which is where we
     want to break if the current word extends past the end of the
     current line */
    int last_word_break = -1;
    char current_char;
    int current_index;
    int text_width;
    int width = 0;

    /* ### are we losing information here? */
    text_width = Fix2Long(*text_width_fp);

    for(current_index = text_start, current_char = text[current_index];
        current_index < text_end;
        current_index++, current_char = text[current_index])
    {
        /* ### do we do this? */
        if(current_char == '\r')
        {
            *text_offset = current_index + 1;
            return smBreakWord;
        }

        if(current_index > text_start
           && current_char != ' '
           && text[current_index - 1] == ' ')
        {
            last_word_break = current_index - 1;
        }

        width += CharWidth(current_char);

        if(width > text_width)
        {
            /* we got our char */
            if(last_word_break == -1)
            {
                /* d'oh, we are on the first word */
                if(*text_offset)
                {
                    /* beginning of the line, break here */
                    *text_offset = current_index - 1;
                    return smBreakChar;
                }
                *text_offset = current_index - 1;
                return smBreakWord;
            }
            else
            {
                *text_offset = last_word_break;
                return smBreakWord;
            }
        }
    }
    /* if we got here, that means the run did not extend past the end of
     the current line */
    *text_width_fp = Long2Fix(text_width - width);
    *text_offset = current_index;
    return smBreakOverflow;
}

INTEGER Executor::C_ReplaceText(Handle base_text, Handle subst_text, Str15 key)
{
    INTEGER retval;

    warning_unimplemented("not tested much");

    retval = 0;
    HLockGuard guard(subst_text);
    Ptr p;
    INTEGER len;
    LONGINT offset;
    LONGINT l;

    p = (Ptr)*subst_text;
    len = GetHandleSize(subst_text);
    offset = 0;
    while(retval >= 0 && (l = Munger(base_text, offset, (Ptr)key + 1, key[0], nullptr, 1)) >= 0)
    {
        offset = Munger(base_text,
                        l, (Ptr)key + 1, key[0], p, len);
        if(offset < 0)
            retval = offset;
        else
            ++retval;
    }

    return retval;
}

/* StringToExtended is now StringToExtended */
FormatStatus Executor::C_StringToExtended(
    Str255 string, NumFormatStringRec *formatp, NumberParts *partsp,
    Extended80 *xp) /* TTS TODO */
{
    FormatStatus retval;
    double d;
    char buf[256];

    memcpy(buf, string + 1, string[0]);
    buf[string[0]] = 0;
    sscanf(buf, "%lg", &d);
    ieee_to_x80((ieee_t)d, xp);
    warning_unimplemented("");
    retval = noErr;
    return retval;
}

/* ── Number formats (Inside Macintosh: Text 5-39..5-57) ─────────────────
 * MacPhoenix. StringToFormatRec keeps the format string itself in the
 * (opaque to applications) NumFormatStringRec, and ExtendedToString lays a
 * number out by it: up to three parts (positive;negative;zero), digit
 * places 0 (always shown) and # (shown when significant), a decimal point,
 * an exponent (e+ always signs it, e- only when negative; written E+/E-
 * as on 7.5.5), and literal text around the digits. AppleScript writes its
 * reals this way: "###0.0############;..." and "0.0#############e+##0;...".
 * Integer separators follow the format, including Works' quoted commas.
 * The ^ places are still treated like #. */
namespace
{
enum
{
    fFormatOK = 0,
    fFormatOverflow = 8,
    fEmptyFormatString = 13,
    kFormatRecVersion = 0x4D, /* ours: the raw format string follows */
};

struct NumPart
{
    struct Separator
    {
        int placesBefore;
        std::string text;
    };
    std::vector<Separator> separators;
    int intPlaces = 0;
    std::string prefix, suffix;
    int intReq = 0, decReq = 0, decOpt = 0, expReq = 0;
    bool point = false, exp = false, expPlus = false;
};

NumPart parse_num_part(const std::string &f)
{
    NumPart p;
    auto digit = [](char c) { return c == '#' || c == '0' || c == '^'; };
    enum { Before, Int, Dec, Exp, After } state = Before;
    for(size_t i = 0; i < f.size(); i++)
    {
        char c = f[i];
        std::string &lit = state == Before ? p.prefix : p.suffix;
        if(c == '\'')
        {
            size_t close = f.find('\'', i + 1);
            auto text = f.substr(i + 1, close == std::string::npos ? close : close - i - 1);
            if(state == Int && close < f.size() - 1 && digit(f[close + 1]))
            {
                p.separators.push_back({p.intPlaces, text});
                i = close;
                continue;
            }
            lit += text;
            i = close == std::string::npos ? f.size() : close;
            if(state != Before)
                state = After;
        }
        else if(digit(c))
        {
            if(state == Before || state == Int)
            {
                state = Int;
                p.intPlaces++;
                if(c == '0')
                    p.intReq++;
            }
            else if(state == Dec)
                (c == '0' ? p.decReq : p.decOpt)++;
            else if(state == Exp)
            {
                if(c == '0')
                    p.expReq++;
            }
            else
                lit += c;
        }
        else if(c == '.' && (state == Before || state == Int))
        {
            p.point = true;
            state = Dec;
        }
        else if((c == 'e' || c == 'E') && i + 1 < f.size() && (f[i + 1] == '+' || f[i + 1] == '-')
                && state != Before && state != After)
        {
            p.exp = true;
            p.expPlus = f[i + 1] == '+';
            state = Exp;
            ++i;
        }
        else if(c == ',' && (state == Int || state == Before))
        {
            if(state == Int)
                p.separators.push_back({p.intPlaces, ","});
        }
        else
        {
            if(state != Before)
                state = After;
            (state == Before ? p.prefix : p.suffix) += c;
        }
    }
    return p;
}

/* digits with trailing zeros past the required count taken off */
void trim_decimals(std::string &digits, int required)
{
    while((int)digits.size() > required && digits.back() == '0')
        digits.pop_back();
}

std::optional<std::string> format_number(long double v, const NumPart &p)
{
    int maxDec = p.decReq + p.decOpt;
    std::string intDigits, decDigits, expText;
    char buf[128];
    if(p.exp)
    {
        int e = 0;
        if(v != 0)
        {
            snprintf(buf, sizeof buf, "%.*Le", maxDec, v);
            char *ep = strchr(buf, 'e');
            e = atoi(ep + 1);
            *ep = 0;
        }
        else
            snprintf(buf, sizeof buf, "%.*Lf", maxDec, (long double)0);
        std::string m = buf;
        size_t dot = m.find('.');
        intDigits = m.substr(0, dot);
        decDigits = dot == std::string::npos ? "" : m.substr(dot + 1);
        std::string ed = std::to_string(e < 0 ? -e : e);
        while((int)ed.size() < p.expReq)
            ed = "0" + ed;
        expText = std::string("E") + (e < 0 ? "-" : p.expPlus ? "+" : "") + ed;
    }
    else
    {
        snprintf(buf, sizeof buf, "%.*Lf", maxDec, v);
        std::string m = buf;
        size_t dot = m.find('.');
        intDigits = m.substr(0, dot);
        decDigits = dot == std::string::npos ? "" : m.substr(dot + 1);
        if(p.intReq == 0 && intDigits == "0" && (p.point || !p.intPlaces))
            intDigits.clear();
        while((int)intDigits.size() < p.intReq)
            intDigits = "0" + intDigits;
    }
    // Align the rounded digits to the right. Suppress separators whose
    // left group is empty. Insert rightmost first to keep offsets stable.
    int unused = p.intPlaces - (int)intDigits.size();
    if(unused < 0 && p.intPlaces && !p.exp)
        return std::nullopt;
    for(auto it = p.separators.rbegin(); it != p.separators.rend(); ++it)
        if(it->placesBefore > unused)
            intDigits.insert(it->placesBefore - unused, it->text);

    // The Quadra retains the first optional decimal even for integers.
    trim_decimals(decDigits, std::max(p.decReq, maxDec ? 1 : 0));
    std::string out = p.prefix + intDigits;
    if(p.point)
        out += "." + decDigits;
    return out + expText + p.suffix;
}
}

FormatStatus Executor::C_ExtendedToString(
    Extended80 *xp, NumFormatStringRec *formatp, NumberParts *partsp,
    Str255 string)
{
    long double val = x80_to_ieee(xp);
    char buf[256];

    if(!formatp || formatp->fVersion != kFormatRecVersion)
    {
        /* Not one of ours: as near as printf gets. */
        snprintf(buf, sizeof buf, "%Lg", val);
        str255_from_c_string(string, buf);
        return fFormatOK;
    }

    std::string all((const char *)formatp->data, formatp->fLength);
    std::vector<std::string> parts;
    for(size_t from = 0;;)
    {
        size_t semi = all.find(';', from);
        parts.push_back(all.substr(from, semi == std::string::npos ? std::string::npos : semi - from));
        if(semi == std::string::npos)
            break;
        from = semi + 1;
    }

    size_t part = 0;
    if(val == 0 && parts.size() > 2)
        part = 2;
    else if(val < 0 && parts.size() > 1)
        part = 1;
    auto out = format_number(val < 0 ? -val : val, parse_num_part(parts[part]));
    if(!out)
        return fFormatOverflow;
    if(val < 0 && part == 0)
        out->insert(0, "-");
    str255_from_c_string(string, out->c_str());
    return fFormatOK;
}

FormatStatus Executor::C_StringToFormatRec(
    ConstStringPtr in_string, NumberParts *partsp,
    NumFormatStringRec *out_string)
{
    int n = std::min<int>(in_string[0], sizeof out_string->data);
    if(n == 0)
        return fEmptyFormatString;
    out_string->fLength = n;
    out_string->fVersion = kFormatRecVersion;
    memcpy(out_string->data, in_string + 1, n);
    return fFormatOK;
}

ToggleResults Executor::C_ToggleDate(LongDateTime *lsecsp, LongDateField field,
                                     DateDelta delta, INTEGER ch,
                                     TogglePB *paramsp) /* TTS TODO */
{
    ToggleResults retval;

    warning_unimplemented("");
    retval = 0;
    return retval;
}

/* MacPhoenix: TruncText and TruncString (Inside Macintosh: Text 5-?):
   text wider than width (in the current port's font) loses characters at
   the end, or in the middle (truncMiddle, $4000), for an ellipsis.
   TruncString was a stub that claimed to truncate and didn't; TruncText
   was missing (Marathon's preferences). Single-byte scripts only. */
static INTEGER trunc_text(INTEGER width, unsigned char *text, int *length, TruncCode code)
{
    int len = *length;
    if(len <= 0 || TextWidth((Ptr)text, 0, len) <= width)
        return NotTruncated;

    static unsigned char ellipsis = 0xC9;       /* "…" */
    int ewidth = TextWidth((Ptr)&ellipsis, 0, 1);
    if(ewidth > width)
    {
        *length = 0;
        return TruncErr;
    }
    std::vector<unsigned char> orig(text, text + len);
    bool middle = (code & truncMiddle) != 0;
    int best = 0;                               /* characters kept */
    for(int keep = len - 1; keep >= 0; keep--)
    {
        int head = middle ? (keep + 1) / 2 : keep, tail = keep - head;
        int w = TextWidth((Ptr)orig.data(), 0, head) + ewidth
            + (tail ? TextWidth((Ptr)orig.data(), len - tail, tail) : 0);
        if(w <= width)
        {
            best = keep;
            break;
        }
    }
    int head = middle ? (best + 1) / 2 : best, tail = best - head;
    memcpy(text, orig.data(), head);
    text[head] = ellipsis;
    memcpy(text + head + 1, orig.data() + len - tail, tail);
    *length = best + 1;
    return Truncated;
}

INTEGER Executor::C_TruncText(INTEGER width, Ptr textPtr, GUEST<INTEGER> *length,
                              TruncCode code)
{
    int len = *length;
    INTEGER result = trunc_text(width, (unsigned char *)textPtr, &len, code);
    *length = len;
    return result;
}

INTEGER Executor::C_TruncString(INTEGER width, Str255 string,
                                TruncCode code)
{
    int len = string[0];
    INTEGER result = trunc_text(width, string + 1, &len, code);
    string[0] = len;
    return result;
}

LONGINT Executor::C_VisibleLength(Ptr textp, LONGINT len)
{
    warning_unimplemented("poorly implemented -- what about other white space");

    warning_trace_info("%.*s", (int)len, textp);
    while(len > 0 && textp[len - 1] == ' ')
        --len;
    return len;
}

void Executor::C_LongDateToSeconds(LongDateRec *ldatep, GUEST<ULONGINT> *secs_outp)
{
    long long secs;
    LONGINT high, low;
    INTEGER hour;

    hour = ldatep->hour;
    if(ldatep->pm && hour < 12)
        hour += 12;

    secs = ROMlib_long_long_secs(ldatep->year, ldatep->month,
                                 ldatep->day, hour,
                                 ldatep->minute, ldatep->second);
    high = secs >> 32;
    low = secs;
    secs_outp[0] = high;
    secs_outp[1] = low;
}

void Executor::C_LongSecondsToDate(GUEST<ULONGINT> *secs_inp, LongDateRec *ldatep)

{
    long long secs;
    INTEGER pm;

    secs = ((long long)secs_inp[0] << 32) | secs_inp[1];
    date_to_swapped_fields(secs, &ldatep->year, &ldatep->month, &ldatep->day,
                           &ldatep->hour, &ldatep->minute, &ldatep->second,
                           &ldatep->dayOfWeek, &ldatep->dayOfYear,
                           &ldatep->weekOfYear);

    pm = (ldatep->hour >= 12) ? 1 : 0; /* noon is PM */
    ldatep->pm = pm;
}

/*
 * NOTE: At least some of these need to be implemented if we want
 *	 Resolve to work
 */

#if 0
ParseTable

PortionText

FindScriptRun

IsSpecialFont

RawPrinterValues

NPixel2Char

CharToPixel

DrawJustified

PortionLine

ReplaceText

TruncText

TrunString

NFindWord

ValidDate

StringToExtended

ExtendedToString

FormatRecToString

StringToFormatRec

ToggleDate

LongSecondsToDate

LongDateToSeconds

IntlTokenize

GetFormatOrder
#endif

OSErr Executor::C_InitDateCache(DateCachePtr cache) /* TTS TODO */
{
    warning_unimplemented("");
    return noErr;
}

INTEGER Executor::C_CharByte(Ptr textBuf, INTEGER textOffset)
{
    warning_unimplemented("");
    /* Single-byte character */
    return 0;
}

Fixed Executor::C_PortionLine(Ptr textPtr, LONGINT textLen,
                              JustStyleCode styleRunPosition, Point numer,
                              Point denom)
{
    Fixed retval;

    warning_unimplemented("");
    retval = 0x10000;
    return retval;
}

void Executor::C_DrawJustified(Ptr textPtr, LONGINT textLength, Fixed slop,
                               JustStyleCode styleRunPosition, Point numer,
                               Point denom)
{
    GUEST<Point> swapped_numer;
    GUEST<Point> swapped_denom;

    warning_unimplemented("poorly implemented");
    swapped_numer.h = numer.h;
    swapped_numer.v = numer.v;
    swapped_denom.h = denom.h;
    swapped_denom.v = denom.v;
    text_helper(textLength, textPtr, &swapped_numer, &swapped_denom, 0, 0,
                text_helper_draw);
}

ScriptRunStatus Executor::C_FindScriptRun(
    Ptr textPtr, LONGINT textLen, GUEST<LONGINT> *lenUsedp)
{
    warning_unimplemented("");
    *lenUsedp = 1;
    return 0;
}

INTEGER Executor::C_PixelToChar(Ptr textBuf, LONGINT textLen, Fixed slop,
                                Fixed pixelWidth, Boolean *leadingEdgep,
                                GUEST<Fixed> *widthRemainingp,
                                JustStyleCode styleRunPosition, Point numer,
                                Point denom)
{
    GUEST<INTEGER> *locs;
    INTEGER retval, i;
    GUEST<Point> swapped_numer;
    GUEST<Point> swapped_denom;
    INTEGER int_pix_width;

    warning_unimplemented("poorly implemented");

    locs = (GUEST<INTEGER> *)alloca(sizeof(INTEGER) * (textLen + 1));

    swapped_numer.h = numer.h;
    swapped_numer.v = numer.v;
    swapped_denom.h = denom.h;
    swapped_denom.v = denom.v;

    int_pix_width = pixelWidth >> 16;

    text_helper(textLen, textBuf, &swapped_numer, &swapped_denom, 0, locs,
                text_helper_measure);

    /* NOTE: we could distribute slop here, or we could adjust text_helper
     to account for slop (probably better in the long run).  Right now,
     we do neither.  Ick. */

    if(int_pix_width >= locs[textLen])
    {
        retval = textLen;
        *leadingEdgep = false;
        *widthRemainingp = pixelWidth - (locs[textLen] << 16);
    }
    else
    {
        *widthRemainingp = -1;
        for(i = 0; int_pix_width > locs[i]; ++i)
            ;
        if((i > 0) && ((int_pix_width - locs[i - 1]) > (locs[i] - int_pix_width)))
        {
            retval = i - 1;
            *leadingEdgep = false;
        }
        else
        {
            retval = i;
            *leadingEdgep = true;
        }
    }
    return retval;
}

INTEGER Executor::C_CharToPixel(Ptr textBuf, LONGINT textLen, Fixed slop,
                                LONGINT offset, INTEGER direction,
                                JustStyleCode styleRunPosition, Point numer,
                                Point denom)
{
    INTEGER retval;
    GUEST<Point> swapped_numer, swapped_denom;

    warning_unimplemented("poorly implemented");

    swapped_numer.h = numer.h;
    swapped_numer.v = numer.v;
    swapped_denom.h = denom.h;
    swapped_denom.v = denom.v;
    retval = text_helper(offset, textBuf, &swapped_numer, &swapped_denom,
                         0, 0, text_helper_measure);
    retval += (slop / textLen) >> 16;
    return retval;
}

/* MacPhoenix: the Text Utilities' case and diacritical conversions on
   MacRoman text, Roman's rules for every script (Executor's text is
   MacRoman). Bytes $80-$FF as Mac OS 8.6's answer them on the G3 for the
   system script and for Roman alike (tests/guest/difftest/textutil.c,
   ref/textutil-g3-8.6.txt); below $80 only the ASCII letters change.
   Indexed by the _LwrText family's flags: 0 lower, $200 strip, $400
   upper, $600 strip and upper. */
static const unsigned char roman_case[4][128] = {
    /* LowerText */
    {
        0x8A, 0x8C, 0x8D, 0x8E, 0x96, 0x9A, 0x9F, 0x87, 0x88, 0x89, 0x8A, 0x8B, 0x8C, 0x8D, 0x8E, 0x8F,
        0x90, 0x91, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99, 0x9A, 0x9B, 0x9C, 0x9D, 0x9E, 0x9F,
        0xA0, 0xA1, 0xA2, 0xA3, 0xA4, 0xA5, 0xA6, 0xA7, 0xA8, 0xA9, 0xAA, 0xAB, 0xAC, 0xAD, 0xBE, 0xBF,
        0xB0, 0xB1, 0xB2, 0xB3, 0xB4, 0xB5, 0xB6, 0xB7, 0xB8, 0xB9, 0xBA, 0xBB, 0xBC, 0xBD, 0xBE, 0xBF,
        0xC0, 0xC1, 0xC2, 0xC3, 0xC4, 0xC5, 0xC6, 0xC7, 0xC8, 0xC9, 0xCA, 0x88, 0x8B, 0x9B, 0xCF, 0xCF,
        0xD0, 0xD1, 0xD2, 0xD3, 0xD4, 0xD5, 0xD6, 0xD7, 0xD8, 0xD8, 0xDA, 0xDB, 0xDC, 0xDD, 0xDE, 0xDF,
        0xE0, 0xE1, 0xE2, 0xE3, 0xE4, 0x89, 0x90, 0x87, 0x91, 0x8F, 0x92, 0x94, 0x95, 0x93, 0x97, 0x99,
        0xF0, 0x98, 0x9C, 0x9E, 0x9D, 0xF5, 0xF6, 0xF7, 0xF8, 0xF9, 0xFA, 0xFB, 0xFC, 0xFD, 0xFE, 0xFF,
    },
    /* StripText */
    {
        0x41, 0x41, 0x43, 0x45, 0x4E, 0x4F, 0x55, 0x61, 0x61, 0x61, 0x61, 0x61, 0x61, 0x63, 0x65, 0x65,
        0x65, 0x65, 0x69, 0x69, 0x69, 0x69, 0x6E, 0x6F, 0x6F, 0x6F, 0x6F, 0x6F, 0x75, 0x75, 0x75, 0x75,
        0xA0, 0xA1, 0xA2, 0xA3, 0xA4, 0xA5, 0xA6, 0xA7, 0xA8, 0xA9, 0xAA, 0xAB, 0xAC, 0xAD, 0xAE, 0x4F,
        0xB0, 0xB1, 0xB2, 0xB3, 0xB4, 0xB5, 0xB6, 0xB7, 0xB8, 0xB9, 0xBA, 0xBB, 0xBC, 0xBD, 0xBE, 0x6F,
        0xC0, 0xC1, 0xC2, 0xC3, 0xC4, 0xC5, 0xC6, 0xC7, 0xC8, 0xC9, 0xCA, 0x41, 0x41, 0x4F, 0xCE, 0xCF,
        0xD0, 0xD1, 0xD2, 0xD3, 0xD4, 0xD5, 0xD6, 0xD7, 0x79, 0x59, 0xDA, 0xDB, 0xDC, 0xDD, 0xDE, 0xDF,
        0xE0, 0xE1, 0xE2, 0xE3, 0xE4, 0x41, 0x45, 0x41, 0x45, 0x45, 0x49, 0x49, 0x49, 0x49, 0x4F, 0x4F,
        0xF0, 0x4F, 0x55, 0x55, 0x55, 0x69, 0xF6, 0xF7, 0xF8, 0xF9, 0xFA, 0xFB, 0xFC, 0xFD, 0xFE, 0xFF,
    },
    /* UpperText */
    {
        0x80, 0x81, 0x82, 0x83, 0x84, 0x85, 0x86, 0xE7, 0xCB, 0xE5, 0x80, 0xCC, 0x81, 0x82, 0x83, 0xE9,
        0xE6, 0xE8, 0xEA, 0xED, 0xEB, 0xEC, 0x84, 0xEE, 0xF1, 0xEF, 0x85, 0xCD, 0xF2, 0xF4, 0xF3, 0x86,
        0xA0, 0xA1, 0xA2, 0xA3, 0xA4, 0xA5, 0xA6, 0xA7, 0xA8, 0xA9, 0xAA, 0xAB, 0xAC, 0xAD, 0xAE, 0xAF,
        0xB0, 0xB1, 0xB2, 0xB3, 0xB4, 0xB5, 0xB6, 0xB7, 0xB8, 0xB9, 0xBA, 0xBB, 0xBC, 0xBD, 0xAE, 0xAF,
        0xC0, 0xC1, 0xC2, 0xC3, 0xC4, 0xC5, 0xC6, 0xC7, 0xC8, 0xC9, 0xCA, 0xCB, 0xCC, 0xCD, 0xCE, 0xCE,
        0xD0, 0xD1, 0xD2, 0xD3, 0xD4, 0xD5, 0xD6, 0xD7, 0xD9, 0xD9, 0xDA, 0xDB, 0xDC, 0xDD, 0xDE, 0xDF,
        0xE0, 0xE1, 0xE2, 0xE3, 0xE4, 0xE5, 0xE6, 0xE7, 0xE8, 0xE9, 0xEA, 0xEB, 0xEC, 0xED, 0xEE, 0xEF,
        0xF0, 0xF1, 0xF2, 0xF3, 0xF4, 0x49, 0xF6, 0xF7, 0xF8, 0xF9, 0xFA, 0xFB, 0xFC, 0xFD, 0xFE, 0xFF,
    },
    /* StripUpperText */
    {
        0x41, 0x41, 0x43, 0x45, 0x4E, 0x4F, 0x55, 0x41, 0x41, 0x41, 0x41, 0x41, 0x41, 0x43, 0x45, 0x45,
        0x45, 0x45, 0x49, 0x49, 0x49, 0x49, 0x4E, 0x4F, 0x4F, 0x4F, 0x4F, 0x4F, 0x55, 0x55, 0x55, 0x55,
        0xA0, 0xA1, 0xA2, 0xA3, 0xA4, 0xA5, 0xA6, 0xA7, 0xA8, 0xA9, 0xAA, 0xAB, 0xAC, 0xAD, 0xAE, 0x4F,
        0xB0, 0xB1, 0xB2, 0xB3, 0xB4, 0xB5, 0xB6, 0xB7, 0xB8, 0xB9, 0xBA, 0xBB, 0xBC, 0xBD, 0xAE, 0x4F,
        0xC0, 0xC1, 0xC2, 0xC3, 0xC4, 0xC5, 0xC6, 0xC7, 0xC8, 0xC9, 0xCA, 0x41, 0x41, 0x4F, 0xCE, 0xCE,
        0xD0, 0xD1, 0xD2, 0xD3, 0xD4, 0xD5, 0xD6, 0xD7, 0x59, 0x59, 0xDA, 0xDB, 0xDC, 0xDD, 0xDE, 0xDF,
        0xE0, 0xE1, 0xE2, 0xE3, 0xE4, 0x41, 0x45, 0x41, 0x45, 0x45, 0x49, 0x49, 0x49, 0x49, 0x4F, 0x4F,
        0xF0, 0x4F, 0x55, 0x55, 0x55, 0x49, 0xF6, 0xF7, 0xF8, 0xF9, 0xFA, 0xFB, 0xFC, 0xFD, 0xFE, 0xFF,
    },
};

void Executor::ROMlib_text_case(Ptr textp, INTEGER len, uint16_t flags)
{
    int which = (flags >> 9) & 3;
    unsigned char *p = (unsigned char *)textp;
    for(INTEGER i = 0; i < len; i++)
    {
        unsigned char c = p[i];
        if(c >= 0x80)
            p[i] = roman_case[which][c - 0x80];
        else if((which & 2) && c >= 'a' && c <= 'z')
            p[i] = c - 'a' + 'A';
        else if(which == 0 && c >= 'A' && c <= 'Z')
            p[i] = c - 'A' + 'a';
    }
}

void Executor::C_LowercaseText(Ptr textp, INTEGER len, ScriptCode script)
{
    ROMlib_text_case(textp, len, 0x000);
}

void Executor::C_UppercaseText(Ptr textp, INTEGER len, ScriptCode script)
{
    ROMlib_text_case(textp, len, 0x400);
}

void Executor::C_StripDiacritics(Ptr textp, INTEGER len, ScriptCode script)
{
    ROMlib_text_case(textp, len, 0x200);
}

void Executor::C_UppercaseStripDiacritics(
    Ptr textp, INTEGER len, ScriptCode script)
{
    ROMlib_text_case(textp, len, 0x600);
}

void Executor::C_TextUtilFunctions(
    short selector,
    Ptr textp,
    INTEGER len,
    ScriptCode script)
{
    switch(selector)
    {
        case 0x0000:
            C_LowercaseText(textp, len, script);
            break;
        case 0x0200:
            C_StripDiacritics(textp, len, script);
            break;
        case 0x0400:
            C_UppercaseText(textp, len, script);
            break;
        case 0x0600:
            C_UppercaseStripDiacritics(textp, len, script);
            break;
    }
}

