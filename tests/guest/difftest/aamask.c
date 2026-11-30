/* aamask: QuickTime Player 4's antialiased window title, step by step,
   differential (tools/difftest/run.py aamask --target executor-9.0.4
   [--dump]). The Player records the title's DrawString in a picture at its
   size, draws the picture four times as large into a 1-bit world, shrinks
   that with CopyBits ditherCopy into an 8-bit world of greys (clut 40): the
   mask; then paints the big world black and CopyDeepMasks it through the
   mask into the window, three times in three colours. Executor drew a black
   box (CopyDeepMask turned the mask into a region), then nothing. */
#include "probe.h"

#define W 86
#define H 13

static GWorldPtr big, mask_gw, dst;
static Rect small, large;

static void title_mask(const char *key, INTEGER mode)
{
    PicHandle pic;
    char k[64];

    SetGWorld(big, NULL);
    pic = OpenPicture(&small);
    TextFont(21);
    TextSize(12);
    TextFace(65);
    ForeColor(blackColor);
    BackColor(whiteColor);
    MoveTo(0, 10);
    DrawString("\pUntitled 1");
    ClosePicture();
    EraseRect(&large);
    DrawPicture(pic, &large);
    KillPicture(pic);
    sprintf(k, "%s.big", key);
    probe_pixels(k, big);

    SetGWorld(mask_gw, NULL);
    ForeColor(blackColor);
    BackColor(whiteColor);
    EraseRect(&small);
    CopyBits(&((GrafPtr)big)->portBits, &((GrafPtr)mask_gw)->portBits, &large, &small, mode, NULL);
    sprintf(k, "%s.mask", key);
    probe_pixels(k, mask_gw);
}

static void deep(const char *key, unsigned short grey, unsigned short dst_grey)
{
    RGBColor c, d;
    char k[64];

    SetGWorld(big, NULL);
    PaintRect(&large);

    SetGWorld(dst, NULL);
    d.red = d.green = d.blue = dst_grey;
    RGBForeColor(&d);
    PaintRect(&small);
    c.red = c.green = c.blue = grey;
    RGBForeColor(&c);
    d.red = d.green = d.blue = 0xFFFF;
    RGBBackColor(&d);
    CopyDeepMask(&((GrafPtr)big)->portBits, &((GrafPtr)mask_gw)->portBits, &((GrafPtr)dst)->portBits,
                 &small, &small, &small, srcCopy, NULL);
    sprintf(k, "%s.deep", key);
    probe_pixels(k, dst);
    {
        /* each row's first pixel's red */
        PixMapHandle pm = GetGWorldPixMap(dst);
        unsigned char *b = (unsigned char *)GetPixBaseAddr(pm), reds[H];
        long rb = (**pm).rowBytes & 0x3FFF;
        int y;
        for(y = 0; y < H; y++)
            reds[y] = b[y * rb + 1];
        sprintf(k, "%s.reds", key);
        out_hex(k, reds, H);
    }
}


/* the picture alone: its size in bytes, drawn at its own size and twice */
static void picture_only(void)
{
    PicHandle pic;
    Rect r2;
    SetGWorld(big, NULL);
    pic = OpenPicture(&small);
    TextFont(21);
    TextSize(12);
    TextFace(65);
    ForeColor(blackColor);
    BackColor(whiteColor);
    MoveTo(0, 10);
    DrawString("\pUntitled 1");
    ClosePicture();
    out("pic.size", "%ld", GetHandleSize((Handle)pic));
    out_hex("pic.data", *pic, GetHandleSize((Handle)pic) < 96 ? GetHandleSize((Handle)pic) : 96);
    EraseRect(&large);
    DrawPicture(pic, &small);
    probe_pixels("pic.at1", big);
    EraseRect(&large);
    SetRect(&r2, 0, 0, W * 2, H * 2);
    DrawPicture(pic, &r2);
    probe_pixels("pic.at2", big);
    KillPicture(pic);
}


/* the same inputs on both machines: a mask of 13 rows of greys (each
   row's index 0, 20, 40 ... 240 of clut 40) through CopyDeepMask, a black
   source, a grey destination; and a 1-bit pattern of known density
   (1 pixel in 16, 4, 8, 12, 16 of 16 per 4x4 cell) shrunk 4:1 */
static void blend_section(void)
{
    PixMapHandle pm = GetGWorldPixMap(mask_gw);
    Ptr base = GetPixBaseAddr(pm);
    long rb = (**pm).rowBytes & 0x3FFF;
    int x, y;
    for(y = 0; y < H; y++)
        for(x = 0; x < W; x++)
            ((unsigned char *)base)[y * rb + x] = (unsigned char)(y * 20);
    probe_pixels("blend.mask", mask_gw);
    deep("blend.d7", 0xD7D7, 0xAAAA);
    deep("blend.black", 0, 0x5555);
}

static void shrink(INTEGER mode, const char *key)
{
    PixMapHandle pm = GetGWorldPixMap(big);
    Ptr base = GetPixBaseAddr(pm);
    long rb = (**pm).rowBytes & 0x3FFF;
    int x, y;
    char k[64];
    /* cell column c (of 86) has (c % 5) * 4 of its 16 pixels set, 1 if 0 */
    for(y = 0; y < H * 4; y++)
        for(x = 0; x < W * 4; x++)
        {
            int c = x / 4, i = (y % 4) * 4 + x % 4, n = (c % 5) * 4;
            int on = n ? i < n : i == 0;
            unsigned char *b = (unsigned char *)base + y * rb + x / 8;
            if(on)
                *b |= 0x80 >> (x % 8);
            else
                *b &= ~(0x80 >> (x % 8));
        }
    SetGWorld(mask_gw, NULL);
    ForeColor(blackColor);
    BackColor(whiteColor);
    EraseRect(&small);
    CopyBits(&((GrafPtr)big)->portBits, &((GrafPtr)mask_gw)->portBits, &large, &small, mode, NULL);
    sprintf(k, "%s.mask", key);
    probe_pixels(k, mask_gw);
    {
        PixMapHandle mp = GetGWorldPixMap(mask_gw);
        unsigned char *row = (unsigned char *)GetPixBaseAddr(mp);
        sprintf(k, "%s.row0", key);
        out_hex(k, row, 10);
    }
}

int main(void)
{
    CGrafPtr save_port;
    GDHandle save_device;

    probe_open("aamask");
    SetRect(&small, 0, 0, W, H);
    SetRect(&large, 0, 0, W * 4, H * 4);
    GetGWorld(&save_port, &save_device);
    if(NewGWorld(&big, 1, &large, NULL, NULL, 0) || NewGWorld(&mask_gw, 8, &small, GetCTable(40), NULL, 0)
       || NewGWorld(&dst, 32, &small, NULL, NULL, 0))
    {
        out("gworlds", "failed");
        probe_close();
        return 0;
    }
    LockPixels(GetGWorldPixMap(big));
    LockPixels(GetGWorldPixMap(mask_gw));
    LockPixels(GetGWorldPixMap(dst));

    if(SECTION("picture"))
        picture_only();
    if(SECTION("dither"))
    {
        title_mask("dither", ditherCopy);
        deep("dither.d7", 0xD7D7, 0xAAAA);
        title_mask("dither2", ditherCopy);
        deep("dither2.black", 0, 0xAAAA);
    }
    if(SECTION("blend"))
        blend_section();
    if(SECTION("shrink"))
    {
        shrink(ditherCopy, "shrink.dither");
        shrink(srcCopy, "shrink.srccopy");
    }
    if(SECTION("srccopy"))
        title_mask("srccopy", srcCopy);
    SetGWorld(save_port, save_device);
    probe_close();
    return 0;
}
