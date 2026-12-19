#include "render.h"

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstring>
#include <new>
#include <time.h>
#include <unistd.h>

#include "jpegio.h"
#include "util.h"

#ifndef FUNEOS_RENDER_RULES
#define FUNEOS_RENDER_RULES "dev"
#endif

namespace fd {

namespace {

constexpr size_t kReadBuf = 16u << 10;
constexpr int kBackdropQuality = 90;

int64_t now_ns()
{
    timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000000000 + t.tv_nsec;
}

struct FdSrc {
    jpeg_source_mgr pub;
    int fd;
    JOCTET* buf;
    uint32_t crc;
    uint64_t bytes;
    int err;
    bool eof, eoi;
    uint8_t at;
    uint32_t skip;
};

enum : uint8_t { kInData, kInMark, kInLenHi, kInLenLo, kInSkip };

void eoi_scan(FdSrc* s, const JOCTET* p, size_t n)
{
    size_t i = 0;
    while (i < n && !s->eoi) {
        if (s->at == kInData) {
            const JOCTET* f = (const JOCTET*)memchr(p + i, 0xFF, n - i);
            if (!f)
                return;
            i = (size_t)(f - p) + 1;
            s->at = kInMark;
            continue;
        }
        if (s->at == kInSkip) {
            size_t k = std::min<size_t>(s->skip, n - i);
            s->skip -= (uint32_t)k;
            i += k;
            if (s->skip == 0)
                s->at = kInData;
            continue;
        }
        JOCTET b = p[i++];
        switch (s->at) {
        case kInMark:
            if (b == 0xFF)
                break;
            s->eoi = b == JPEG_EOI;
            s->at = b == 0x00 || b == 0x01 || b == 0xD8 || (b >= JPEG_RST0 && b <= JPEG_RST0 + 7) ? kInData : kInLenHi;
            break;
        case kInLenHi:
            s->skip = (uint32_t)b << 8;
            s->at = kInLenLo;
            break;
        case kInLenLo:
            s->skip = (s->skip | b) > 2 ? (s->skip | b) - 2 : 0;
            s->at = s->skip ? kInSkip : kInData;
            break;
        }
    }
}

size_t fd_read(FdSrc* s)
{
    for (;;) {
        ssize_t n = read(s->fd, s->buf, kReadBuf);
        if (n < 0 && errno == EINTR)
            continue;
        if (n < 0)
            s->err = errno;
        if (n <= 0) {
            s->eof = true;
            return 0;
        }
        s->crc = crc32(s->buf, (size_t)n, s->crc);
        s->bytes += (uint64_t)n;
        return (size_t)n;
    }
}

void s_init(j_decompress_ptr) {}

boolean s_fill(j_decompress_ptr c)
{
    FdSrc* s = (FdSrc*)c->src;
    size_t n = fd_read(s);
    if (n == 0) {
        WARNMS(c, JWRN_JPEG_EOF);
        s->buf[0] = 0xFF;
        s->buf[1] = JPEG_EOI;
        n = 2;
    }
    s->pub.next_input_byte = s->buf;
    s->pub.bytes_in_buffer = n;
    return TRUE;
}

void s_skip(j_decompress_ptr c, long n)
{
    FdSrc* s = (FdSrc*)c->src;
    if (n <= 0)
        return;
    while (n > (long)s->pub.bytes_in_buffer) {
        n -= (long)s->pub.bytes_in_buffer;
        s_fill(c);
    }
    s->pub.next_input_byte += n;
    s->pub.bytes_in_buffer -= (size_t)n;
}

void s_term(j_decompress_ptr) {}

FdSrc* attach(jpeg_decompress_struct& c, int fd)
{
    FdSrc* s = (FdSrc*)(*c.mem->alloc_small)((j_common_ptr)&c, JPOOL_PERMANENT, sizeof(FdSrc));
    s->buf = (JOCTET*)(*c.mem->alloc_small)((j_common_ptr)&c, JPOOL_PERMANENT, kReadBuf);
    s->fd = fd;
    s->crc = 0;
    s->bytes = 0;
    s->err = 0;
    s->eof = s->eoi = false;
    s->at = kInData;
    s->skip = 0;
    s->pub.init_source = s_init;
    s->pub.fill_input_buffer = s_fill;
    s->pub.skip_input_data = s_skip;
    s->pub.resync_to_restart = jpeg_resync_to_restart;
    s->pub.term_source = s_term;
    s->pub.bytes_in_buffer = 0;
    s->pub.next_input_byte = nullptr;
    c.src = &s->pub;
    return s;
}

const char* refuse(jpeg_decompress_struct& c, int w, int h, int progressive_max = 0)
{
    bool bound = progressive_max > 0 && (int)c.image_width <= progressive_max && (int)c.image_height <= progressive_max;
    if (c.progressive_mode && !bound)
        return "progressive";
    if (c.arith_code)
        return "arithmetic coded";
    if (c.data_precision != 8)
        return "not 8 bit";
    if (c.num_components == 1 ? c.jpeg_color_space != JCS_GRAYSCALE
                              : c.num_components != 3 ||
                                    (c.jpeg_color_space != JCS_YCbCr && c.jpeg_color_space != JCS_RGB))
        return "not gray, YCbCr or RGB";
    if (jpeg_has_multiple_scans(&c) && !bound)
        return "more than one scan";
    if ((int)c.image_width > kSrcMaxSide || (int)c.image_height > kSrcMaxSide)
        return "over 8192 px";
    if (w && ((int)c.image_width != w || (int)c.image_height != h))
        return "frame size";
    return nullptr;
}

constexpr int kJpegScans = 100;

struct JStop {
    jpeg_progress_mgr pub;
    const RenderPoll* poll = nullptr;
    volatile bool hit = false, scans = false;
};

void j_poll(j_common_ptr c)
{
    JStop* p = (JStop*)c->progress;
    if (c->is_decompressor && ((j_decompress_ptr)c)->input_scan_number > kJpegScans) {
        p->scans = true;
        ERREXIT(c, JERR_OUT_OF_MEMORY);
    }
    if (p->poll->cut && p->poll->cut(p->poll->ctx)) {
        p->hit = true;
        ERREXIT(c, JERR_OUT_OF_MEMORY);
    }
}

}

struct Scaler {
    int W = 0, H = 0, width = 0;
    bool hdown = false, vdown = false;
    double X = 0, kx = 0, Y = 0, ky = 0;
    int r0 = 0, r1 = 0;
    uint16_t* hi = nullptr;
    uint16_t* hn = nullptr;
    uint16_t* hf = nullptr;
    uint16_t* hl = nullptr;
    uint32_t* sx = nullptr;
    uint32_t* line = nullptr;
    uint32_t* prev = nullptr;
    uint32_t* acc = nullptr;
    JSAMPLE* outl = nullptr;
    int j = 0, prev_r = -1;
    uint32_t sy = 0;
    jpeg_compress_struct* enc = nullptr;
    int64_t enc_ns = 0;
    void (*put)(void* ctx, int y, const JSAMPLE* rgb) = nullptr;
    void* ctx = nullptr;

    bool init(Arena& a, int w, int h, int cols, double x, double xw, double y, double yh, int rfirst, int rend,
              jpeg_compress_struct* e)
    {
        W = w;
        H = h;
        width = cols;
        X = x;
        kx = xw / w;
        Y = y;
        ky = yh / h;
        r0 = rfirst;
        r1 = rend;
        hdown = kx >= 1;
        vdown = ky >= 1;
        enc = e;
        hi = (uint16_t*)a.alloc((size_t)W * 2);
        hn = (uint16_t*)a.alloc((size_t)W * 2);
        hf = (uint16_t*)a.alloc((size_t)W * 2);
        hl = (uint16_t*)a.alloc((size_t)W * 2);
        sx = (uint32_t*)a.alloc((size_t)W * 4);
        line = (uint32_t*)a.alloc((size_t)W * 12);
        prev = (uint32_t*)a.alloc((size_t)W * 12);
        acc = (uint32_t*)a.alloc((size_t)W * 12);
        outl = (JSAMPLE*)a.alloc((size_t)W * 3);
        if (!hi || !hn || !hf || !hl || !sx || !line || !prev || !acc || !outl)
            return false;
        for (int x = 0; x < W; x++) {
            if (hdown) {
                double a0 = X + x * kx, b0 = a0 + kx;
                int i0 = std::max(0, (int)std::floor(a0)), i1 = std::min(width - 1, (int)std::ceil(b0) - 1);
                i1 = std::max(i0, i1);
                int wf = (int)std::lround((std::min(b0, (double)i0 + 1) - std::max(a0, (double)i0)) * 256);
                int wl = i1 > i0 ? (int)std::lround((b0 - i1) * 256) : 0;
                wf = std::max(1, std::min(256, wf));
                wl = std::max(0, std::min(256, wl));
                hi[x] = (uint16_t)i0;
                hn[x] = (uint16_t)(i1 - i0 + 1);
                hf[x] = (uint16_t)wf;
                hl[x] = (uint16_t)wl;
                sx[x] = (uint32_t)wf + (uint32_t)wl + (uint32_t)std::max(0, i1 - i0 - 1) * 256;
            } else {
                double u = X + (x + 0.5) * kx - 0.5;
                int i0 = (int)std::floor(u);
                int f = (int)std::lround((u - i0) * 256);
                if (f >= 256) {
                    i0++;
                    f = 0;
                }
                if (i0 < 0) {
                    i0 = 0;
                    f = 0;
                }
                if (i0 >= width - 1) {
                    i0 = width - 1;
                    f = 0;
                }
                hi[x] = (uint16_t)i0;
                hf[x] = (uint16_t)f;
                sx[x] = 256;
            }
        }
        memset(acc, 0, (size_t)W * 12);
        return true;
    }

    void horizontal(const JSAMPLE* px, uint32_t* d)
    {
        for (int x = 0; x < W; x++, d += 3) {
            const JSAMPLE* p = px + (size_t)hi[x] * 3;
            if (hdown) {
                uint32_t wf = hf[x], wl = hl[x];
                int n = hn[x];
                uint32_t s0 = p[0] * wf, s1 = p[1] * wf, s2 = p[2] * wf;
                for (int i = 1; i < n - 1; i++) {
                    s0 += (uint32_t)p[i * 3] << 8;
                    s1 += (uint32_t)p[i * 3 + 1] << 8;
                    s2 += (uint32_t)p[i * 3 + 2] << 8;
                }
                if (n > 1) {
                    const JSAMPLE* q = p + (size_t)(n - 1) * 3;
                    s0 += q[0] * wl;
                    s1 += q[1] * wl;
                    s2 += q[2] * wl;
                }
                d[0] = s0;
                d[1] = s1;
                d[2] = s2;
            } else {
                uint32_t f = hf[x], g = 256 - f;
                const JSAMPLE* q = f ? p + 3 : p;
                d[0] = p[0] * g + q[0] * f;
                d[1] = p[1] * g + q[1] * f;
                d[2] = p[2] * g + q[2] * f;
            }
        }
    }

    void emit(const uint32_t* v, uint32_t vy)
    {
        for (int x = 0; x < W; x++) {
            uint64_t n = (uint64_t)sx[x] * vy;
            for (int c = 0; c < 3; c++) {
                uint64_t s = v[x * 3 + c];
                uint32_t o = (uint32_t)((s + n / 2) / n);
                outl[x * 3 + c] = (JSAMPLE)std::min<uint32_t>(o, 255);
            }
        }
        if (put) {
            put(ctx, j++, outl);
            return;
        }
        int64_t t = now_ns();
        JSAMPROW r[1] = {outl};
        jpeg_write_scanlines(enc, r, 1);
        enc_ns += now_ns() - t;
        j++;
    }

    void blend(const uint32_t* a, const uint32_t* b, uint32_t f)
    {
        uint32_t g = 256 - f;
        for (int i = 0; i < W * 3; i++)
            acc[i] = a[i] * g + b[i] * f;
        emit(acc, 256);
    }

    void up_row(int r, bool last)
    {
        while (j < H) {
            double v = Y + (j + 0.5) * ky - 0.5;
            int i0 = (int)std::floor(v);
            int f = (int)std::lround((v - i0) * 256);
            if (f >= 256) {
                i0++;
                f = 0;
            }
            if (i0 < r0) {
                i0 = r0;
                f = 0;
            }
            if (i0 >= r1 - 1) {
                i0 = r1 - 1;
                f = 0;
            }
            int i1 = f ? i0 + 1 : i0;
            if (i1 > r && !last)
                return;
            if (i0 == r || i1 == i0)
                blend(i0 == r ? line : prev, i0 == r ? line : prev, 0);
            else
                blend(prev, line, (uint32_t)f);
        }
    }

    void push(int r, const JSAMPLE* px)
    {
        if (vdown) {
            horizontal(px, line);
            double a0 = r, b0 = r + 1.0;
            while (j < H) {
                double s0 = Y + j * ky, s1 = s0 + ky;
                double o = std::min(b0, s1) - std::max(a0, s0);
                if (o > 0) {
                    uint32_t wy = (uint32_t)std::lround(o * 256);
                    for (int i = 0; i < W * 3; i++)
                        acc[i] += line[i] * wy;
                    sy += wy;
                }
                if (s1 > b0 + 1e-9)
                    return;
                if (sy)
                    emit(acc, sy);
                else
                    emit(line, 1);
                memset(acc, 0, (size_t)W * 12);
                sy = 0;
            }
            return;
        }
        std::swap(prev, line);
        horizontal(px, line);
        if (prev_r < 0)
            memcpy(prev, line, (size_t)W * 12);
        prev_r = r;
        up_row(r, false);
    }

    void finish()
    {
        if (vdown) {
            while (j < H) {
                if (sy)
                    emit(acc, sy);
                else
                    emit(line, 1);
                memset(acc, 0, (size_t)W * 12);
                sy = 0;
            }
            return;
        }
        up_row(r1 - 1, true);
    }
};

bool RowScale::init(Arena& a, int w, int h, int ow, int oh, void (*put)(void* ctx, int y, const unsigned char* rgb),
                    void* ctx)
{
    void* m = a.alloc(sizeof(Scaler));
    if (!m)
        return false;
    s_ = new (m) Scaler();
    s_->put = put;
    s_->ctx = ctx;
    return s_->init(a, ow, oh, w, 0, w, 0, h, 0, h, nullptr);
}

void RowScale::push(int y, const unsigned char* rgb) { s_->push(y, rgb); }

void RowScale::finish() { s_->finish(); }

const char* render_rules() { return FUNEOS_RENDER_RULES; }

bool jpeg_check(int fd, int w, int h, Arena& hdr, JpegInfo& out)
{
    out = JpegInfo{};
    if (lseek(fd, 0, SEEK_SET) != 0) {
        out.why = "seek failed";
        return false;
    }
    Arena* prev = Arena::bound();
    hdr.reset();
    hdr.bind();
    jpeg_decompress_struct c;
    JErr err;
    memset(&c, 0, sizeof c);
    c.err = jpeg_std_error(&err.pub);
    j_errors(err);
    volatile bool created = false, ok = false;
    FdSrc* volatile src = nullptr;
    if (setjmp(err.jump)) {
        out.why = err.msg;
        ok = false;
        if (src) {
            while (!src->eof)
                fd_read(src);
            out.crc = src->crc;
            out.size = src->bytes;
        }
    } else {
        jpeg_create_decompress(&c);
        created = true;
        src = attach(c, fd);
        jpeg_read_header(&c, TRUE);
        eoi_scan(src, src->pub.next_input_byte, src->pub.bytes_in_buffer);
        while (!src->eof)
            eoi_scan(src, src->buf, fd_read(src));
        out.crc = src->crc;
        out.size = src->bytes;
        out.eoi = src->eoi;
        if (const char* r = refuse(c, w, h)) {
            out.why = r;
        } else {
            c.out_color_space = JCS_RGB;
            jpeg_calc_output_dimensions(&c);
            out.w = (int)c.image_width;
            out.h = (int)c.image_height;
            ok = !err.truncated && src->eoi;
            if (!ok)
                out.why = "truncated";
        }
    }
    if (created)
        jpeg_destroy_decompress(&c);
    out.peak = hdr.peak();
    if (prev)
        prev->bind();
    else
        Arena::unbind();
    hdr.reset();
    return ok;
}

bool jpeg_check(const uint8_t* p, size_t n, Arena& hdr, JpegInfo& out)
{
    out = JpegInfo{};
    out.size = n;
    out.crc = crc32(p, n);
    FdSrc scan{};
    eoi_scan(&scan, p, n);
    out.eoi = scan.eoi;
    Arena* prev = Arena::bound();
    hdr.reset();
    hdr.bind();
    jpeg_decompress_struct c;
    JErr err;
    JMem mem;
    memset(&c, 0, sizeof c);
    c.err = jpeg_std_error(&err.pub);
    j_errors(err);
    volatile bool created = false, ok = false;
    if (setjmp(err.jump)) {
        out.why = err.msg;
        ok = false;
    } else {
        jpeg_create_decompress(&c);
        created = true;
        m_attach(c, mem, p, n);
        jpeg_read_header(&c, TRUE);
        if (const char* r = refuse(c, 0, 0)) {
            out.why = r;
        } else {
            c.out_color_space = JCS_RGB;
            jpeg_calc_output_dimensions(&c);
            out.w = (int)c.image_width;
            out.h = (int)c.image_height;
            ok = out.eoi;
            if (!ok)
                out.why = "truncated";
        }
    }
    if (created)
        jpeg_destroy_decompress(&c);
    out.peak = hdr.peak();
    if (prev)
        prev->bind();
    else
        Arena::unbind();
    hdr.reset();
    return ok;
}

namespace {

struct RenderIn {
    int fd = -1;
    const uint8_t* p = nullptr;
    size_t n = 0;
    int progressive_max = 0;
};

Render render_in(const RenderIn& in, int w, int h, uint16_t focus_x, uint16_t focus_y, Arena& arena,
                 const RenderPoll& poll, std::vector<uint8_t>& out, RenderStats* stats, std::string* why)
{
    int64_t t0 = now_ns();
    RenderStats z;
    out.clear();
    if (w <= 0 || h <= 0 || (!in.p && lseek(in.fd, 0, SEEK_SET) != 0)) {
        if (why)
            *why = "bad size or seek failed";
        return Render::Failed;
    }
    Arena* prev = Arena::bound();
    arena.reset();
    arena.bind();
    jpeg_decompress_struct c;
    jpeg_compress_struct e;
    JDst dst;
    JErr err;
    JStop prog;
    JMem mem;
    Scaler sc;
    memset(&c, 0, sizeof c);
    memset(&e, 0, sizeof e);
    c.err = e.err = jpeg_std_error(&err.pub);
    j_errors(err);
    prog.pub.progress_monitor = j_poll;
    prog.poll = &poll;
    volatile bool created = false, encoding = false, cut = false;
    volatile Render res = Render::Failed;
    FdSrc* volatile src = nullptr;
    if (setjmp(err.jump)) {
        bool stop = cut || prog.hit;
        res = stop ? Render::Cut : err.pub.msg_code == JERR_OUT_OF_MEMORY ? Render::Capped : Render::Failed;
        if (prog.scans)
            res = Render::Refused;
        if (why)
            *why = prog.scans ? "too many scans" : stop ? "cut" : err.msg;
        out.clear();
    } else {
        jpeg_create_decompress(&c);
        created = true;
        c.progress = &prog.pub;
        if (in.p)
            m_attach(c, mem, in.p, in.n);
        else
            src = attach(c, in.fd);
        jpeg_read_header(&c, TRUE);
        const char* r = refuse(c, 0, 0, in.progressive_max);
        if (r) {
            res = Render::Refused;
            if (why)
                *why = r;
        } else {
            int64_t iw = c.image_width, ih = c.image_height;
            z.src_w = (int)iw;
            z.src_h = (int)ih;
            int64_t cw = iw, ch = ih;
            if (iw * h > ih * w)
                cw = std::max<int64_t>(1, (ih * w + h / 2) / h);
            else
                ch = std::max<int64_t>(1, (iw * h + w / 2) / w);
            double fx = focus_x <= 1000 ? focus_x * (double)iw / 1000 : iw / 2.0;
            double fy = focus_y <= 1000 ? focus_y * (double)ih / 1000 : ih / 3.0;
            int64_t x0 = std::max<int64_t>(0, std::min<int64_t>(iw - cw, std::llround(fx - cw / 2.0)));
            int64_t y0 = std::max<int64_t>(0, std::min<int64_t>(ih - ch, std::llround(fy - ch / 2.0)));
            int num = 8;
            for (int n = 1; n <= 8; n++)
                if (cw * n >= (int64_t)w * 8 && ch * n >= (int64_t)h * 8) {
                    num = n;
                    break;
                }
            c.scale_num = (unsigned)num;
            c.scale_denom = 8;
            c.out_color_space = JCS_RGB;
            c.dct_method = JDCT_ISLOW;
            jpeg_start_decompress(&c);
            double ow = c.output_width, oh = c.output_height;
            double X0 = x0 * ow / iw, XW = cw * ow / iw, Y0 = y0 * oh / ih, YH = ch * oh / ih;
            int cx0 = std::max(0, (int)std::floor(X0));
            int cx1 = std::min((int)ow, std::max(cx0 + 1, (int)std::ceil(X0 + XW)));
            int ry0 = std::max(0, (int)std::floor(Y0));
            int ry1 = std::min((int)oh, std::max(ry0 + 1, (int)std::ceil(Y0 + YH)));
            JDIMENSION xoff = (JDIMENSION)cx0, width = (JDIMENSION)(cx1 - cx0);
            jpeg_crop_scanline(&c, &xoff, &width);
            z.scale_num = num;
            z.cols = (int)width;
            z.rows = ry1 - ry0;
            JSAMPLE* row = (JSAMPLE*)arena.alloc((size_t)width * 3);
            jpeg_create_compress(&e);
            encoding = true;
            d_attach(e, dst, out);
            e.image_width = (JDIMENSION)w;
            e.image_height = (JDIMENSION)h;
            e.input_components = 3;
            e.in_color_space = JCS_RGB;
            jpeg_set_defaults(&e);
            jpeg_set_quality(&e, kBackdropQuality, TRUE);
            if (!row || !sc.init(arena, w, h, (int)width, X0 - xoff, XW, Y0, YH, ry0, ry1, &e))
                ERREXIT(&c, JERR_OUT_OF_MEMORY);
            jpeg_start_compress(&e, TRUE);
            int64_t t = now_ns();
            if (ry0 > 0)
                jpeg_skip_scanlines(&c, (JDIMENSION)ry0);
            z.decode_ns += now_ns() - t;
            for (int y = ry0; y < ry1; y++) {
                if (poll.cut && poll.cut(poll.ctx)) {
                    cut = true;
                    ERREXIT(&c, JERR_OUT_OF_MEMORY);
                }
                JSAMPROW rows[1] = {row};
                t = now_ns();
                jpeg_read_scanlines(&c, rows, 1);
                int64_t t1 = now_ns();
                z.decode_ns += t1 - t;
                sc.push(y, row);
                z.scale_ns += now_ns() - t1;
            }
            int64_t t2 = now_ns();
            sc.finish();
            z.scale_ns += now_ns() - t2;
            t = now_ns();
            jpeg_finish_compress(&e);
            z.encode_ns = sc.enc_ns + now_ns() - t;
            z.scale_ns -= sc.enc_ns;
            jpeg_destroy_compress(&e);
            encoding = false;
            jpeg_abort_decompress(&c);
            res = err.truncated ? Render::Failed : Render::Ok;
            if (err.truncated) {
                out.clear();
                if (why)
                    *why = "truncated";
            }
        }
    }
    if (src && src->err && res == Render::Failed) {
        res = Render::Io;
        out.clear();
        if (why)
            *why = strerror(src->err);
    }
    if (encoding)
        jpeg_destroy_compress(&e);
    if (created)
        jpeg_destroy_decompress(&c);
    z.peak = arena.peak();
    z.total_ns = now_ns() - t0;
    if (stats)
        *stats = z;
    if (prev)
        prev->bind();
    else
        Arena::unbind();
    arena.reset();
    return res;
}

}

Render render_backdrop(int fd, int w, int h, uint16_t focus_x, uint16_t focus_y, Arena& arena, const RenderPoll& poll,
                       std::vector<uint8_t>& out, RenderStats* stats, std::string* why)
{
    RenderIn in;
    in.fd = fd;
    return render_in(in, w, h, focus_x, focus_y, arena, poll, out, stats, why);
}

Render render_backdrop_mem(const uint8_t* p, size_t n, int w, int h, int progressive_max, Arena& arena,
                           const RenderPoll& poll, std::vector<uint8_t>& out, RenderStats* stats, std::string* why)
{
    RenderIn in;
    in.p = p;
    in.n = n;
    in.progressive_max = progressive_max;
    return render_in(in, w, h, kNoFocus, kNoFocus, arena, poll, out, stats, why);
}

}
