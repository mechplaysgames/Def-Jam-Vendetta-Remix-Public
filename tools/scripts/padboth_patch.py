import sys
p=sys.argv[1]; s=open(p).read()
if 'keyboard is always read too' in s: print('already'); raise SystemExit
old='''        data[5] = static_cast<uint8_t>(128 + ry * 127);
    }
    else
    {
        if (IsKeyDown(KEY_UP) || IsKeyDown(KEY_W))'''
new='''        data[5] = static_cast<uint8_t>(128 + ry * 127);
    }
    // The keyboard is always read too: Steam Input / virtual pads often register as gamepad 0 on desktop
    // Linux, which previously disabled keyboard input entirely.
    {
        if (IsKeyDown(KEY_UP) || IsKeyDown(KEY_W))'''
assert s.count(old)==1; s=s.replace(old,new); open(p,'w').write(s); print('patched')
