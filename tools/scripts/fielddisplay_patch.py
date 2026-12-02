import sys
p=sys.argv[1]; s=open(p).read()
if 'PS2X_FIELD_DISPLAY' in s: print('already'); raise SystemExit
old='''    // full-height buffer and a TV shows both, so the host presents the whole buffer instead of
    // line-doubling one field, which halved the vertical resolution.
    (void)smode2;'''
new='''    // full-height buffer and a TV shows both, so the host presents the whole buffer instead of
    // line-doubling one field, which halved the vertical resolution.
    // PS2X_FIELD_DISPLAY=1: for games that render half-height (e.g. 512x224) double-buffered images and rely
    // on interlaced output to fill DH=448, present the first DH/2 lines line-doubled instead.
    static const bool s_fieldDisplay = []()
    {
        const char *v = std::getenv("PS2X_FIELD_DISPLAY");
        return v && v[0] != '\\0' && v[0] != '0';
    }();
    auto applyFieldDisplay = [&](PresentationFrame &frame)
    {
        if (!s_fieldDisplay || !smode2.interlaced || frame.height < 2u || frame.pixels.empty())
            return;
        const size_t stride = static_cast<size_t>(kHostFrameWidth) * 4u;
        for (uint32_t y = frame.height; y-- > 0u;)
        {
            const uint32_t src = y / 2u;
            if (src != y)
                std::memcpy(frame.pixels.data() + y * stride, frame.pixels.data() + src * stride, stride);
        }
    };'''
assert s.count(old)==1; s=s.replace(old,new)
old1='''            normalizePresentationAlpha(result.pixels, result.width, result.height);
            result.displayFbp = displayFrame1.fbp;
            result.sourceFbp = selected1.fbp;
            return result;'''
assert s.count(old1)==1; s=s.replace(old1,old1.replace('            return result;','            applyFieldDisplay(result);\n            return result;'))
old2='''    normalizePresentationAlpha(result.pixels, result.width, result.height);
    result.displayFbp = displayFrame.fbp;
    result.sourceFbp = selected.fbp;
    return result;
}'''
assert s.count(old2)==1; s=s.replace(old2,old2.replace('    return result;\n}','    applyFieldDisplay(result);\n    return result;\n}'))
if '#include <cstdlib>' not in s: s='#include <cstdlib>\n'+s
open(p,'w').write(s); print('patched')
