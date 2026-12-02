import sys
p=sys.argv[1]; s=open(p).read()
if 'fieldDisplayAuto' in s: print('already'); raise SystemExit
assert 'applyFieldDisplay' in s, 'apply fielddisplay_patch.py first'
old='''    static const bool s_fieldDisplay = []()
    {
        const char *v = std::getenv("PS2X_FIELD_DISPLAY");
        return v && v[0] != '\\0' && v[0] != '0';
    }();
    auto applyFieldDisplay = [&](PresentationFrame &frame)
    {
        if (!s_fieldDisplay || !smode2.interlaced || frame.height < 2u || frame.pixels.empty())
            return;'''
new='''    // 1 = auto (only when the two swapped display buffers are closer together than the display height,
    //     i.e. the game renders half-height frames), 2 = always.
    static const int s_fieldDisplay = []()
    {
        const char *v = std::getenv("PS2X_FIELD_DISPLAY");
        return (v && v[0] != '\\0') ? std::atoi(v) : 0;
    }();
    auto applyFieldDisplay = [&](PresentationFrame &frame)
    {
        if (s_fieldDisplay <= 0 || !smode2.interlaced || frame.height < 2u || frame.pixels.empty())
            return;
        if (s_fieldDisplay == 1) // fieldDisplayAuto
        {
            static std::atomic<uint32_t> s_currentFbp{0xFFFFFFFFu};
            static std::atomic<uint32_t> s_otherFbp{0xFFFFFFFFu};
            const uint32_t fbp = frame.displayFbp;
            if (fbp != s_currentFbp.load())
            {
                s_otherFbp.store(s_currentFbp.load());
                s_currentFbp.store(fbp);
            }
            const uint32_t other = s_otherFbp.load();
            const uint32_t fbw = std::max<uint32_t>(decodeDisplayFrame(request.dispfb1).fbw, 1u);
            if (other == 0xFFFFFFFFu)
                return;
            const uint32_t deltaPages = fbp > other ? fbp - other : other - fbp;
            const uint64_t linesApart = static_cast<uint64_t>(deltaPages) * 2048u / (static_cast<uint64_t>(fbw) * 64u);
            if (linesApart >= frame.height)
                return; // full-height buffers (e.g. movies): show as-is
        }'''
assert s.count(old)==1; s=s.replace(old,new)
# ensure displayFbp is set before applyFieldDisplay is called (it is assigned just before in both paths) -> verify order
if '#include <atomic>' not in s: s='#include <atomic>\n'+s
open(p,'w').write(s); print('patched')
