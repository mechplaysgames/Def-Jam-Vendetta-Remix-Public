import sys
p=sys.argv[1]; s=open(p).read()
if 'EE EABI: 5th/6th arguments' in s: print('already'); raise SystemExit
old='''        const uint32_t srcAddr = getRegU32(ctx, 7); // $a3
        const uint32_t dstAddr = readStackU32(rdram, ctx, 16);
        const uint32_t size = readStackU32(rdram, ctx, 20);'''
new='''        const uint32_t srcAddr = getRegU32(ctx, 7); // $a3
        // EE EABI: 5th/6th arguments are passed in $t0/$t1, not on the stack.
        const uint32_t dstAddr = getRegU32(ctx, 8);
        const uint32_t size = getRegU32(ctx, 9);'''
assert s.count(old)==1; s=s.replace(old,new); open(p,'w').write(s); print('patched')
