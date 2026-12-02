import sys
p=sys.argv[1]; s=open(p).read()
if 'PS2X_IOP_IMPORT_TRACE' in s: print('already'); raise SystemExit
old='''        ImportDisposition dispatchImport(const IopImportCall &call, CpuState &cpu)
        {
            const uint32_t a0 = cpu.gpr[4];'''
new='''        ImportDisposition dispatchImport(const IopImportCall &call, CpuState &cpu)
        {
            const uint32_t a0 = cpu.gpr[4];
            // Optional trace (PS2X_IOP_IMPORT_TRACE=1): first 24 calls of each library:ordinal.
            {
                static const bool s_trace = []()
                {
                    const char *v = std::getenv("PS2X_IOP_IMPORT_TRACE");
                    return v && v[0] != '\\0' && v[0] != '0';
                }();
                if (s_trace)
                {
                    static std::map<std::string, uint32_t> s_counts;
                    std::string key = std::string(call.library) + ":" + std::to_string(call.ordinal);
                    const uint32_t n = ++s_counts[key];
                    if (n <= 24u)
                    {
                        std::ostringstream out;
                        out << "[iop-import] " << key << " n=" << n << std::hex
                            << " ra=0x" << cpu.gpr[31] << " a0=0x" << cpu.gpr[4] << " a1=0x" << cpu.gpr[5]
                            << " a2=0x" << cpu.gpr[6] << " a3=0x" << cpu.gpr[7]
                            << " thread=" << std::dec << (kernel.inThread() ? 1 : 0);
                        log(LogLevel::Info, out.str());
                    }
                }
            }'''
assert s.count(old)==1, 'anchor'
s=s.replace(old,new)
for inc in ('#include <map>','#include <sstream>','#include <cstdlib>','#include <string>'):
    if inc not in s: s=inc+'\n'+s
open(p,'w').write(s); print('patched')
