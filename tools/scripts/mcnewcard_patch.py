import sys
p=sys.argv[1]; s=open(p).read()
if 'g_mcCardAnnounced' in s: print('already'); raise SystemExit
old='''                result = state.formatted ? kMcResultSucceed : kMcResultNoFormat;
            }

            setMcCommandResultLocked(kMcCmdGetInfo, result);'''
new='''                result = state.formatted ? kMcResultSucceed : kMcResultNoFormat;
                // Real libmc: the first GetInfo after boot/insertion reports a changed card (-1 formatted,
                // -2 unformatted); only later calls return 0 ("same card"). Games such as Def Jam Vendetta only
                // fetch type/free/format on the "changed" path, so always answering 0 looked like "no card".
                static bool g_mcCardAnnounced[8] = {};
                const size_t key = static_cast<size_t>(port) & 7u;
                if (!g_mcCardAnnounced[key])
                {
                    g_mcCardAnnounced[key] = true;
                    if (state.formatted)
                        result = kMcResultChangedCard;
                }
            }

            setMcCommandResultLocked(kMcCmdGetInfo, result);'''
assert s.count(old)==1; s=s.replace(old,new); open(p,'w').write(s); print('patched')
