import sys
p=sys.argv[1]; s=open(p).read()
if 'inIopRam' in s: print('already'); raise SystemExit
old='''            if (packetAddress == 0u || packetSize < kHeaderSize || packetSize > kMaxPacketSize ||
                !m_memory.ownsRamRange(packetAddress, packetSize))'''
new='''            // Packets are often built on a stack (interrupt handlers use the IOP interrupt stack, which is
            // not tracked as "owned"); any range inside IOP RAM is valid here.
            const auto inIopRam = [](uint32_t address, uint32_t size)
            {
                const uint32_t phys = IopMemory::physicalAddress(address);
                return phys < IopMemory::RamSize && size <= IopMemory::RamSize - phys;
            };
            if (packetAddress == 0u || packetSize < kHeaderSize || packetSize > kMaxPacketSize ||
                !inIopRam(packetAddress, packetSize))'''
assert s.count(old)==1; s=s.replace(old,new)
old2='''                    !m_memory.ownsRamRange(extraSource, extraSize) ||'''
new2='''                    !inIopRam(extraSource, extraSize) ||'''
assert s.count(old2)==1; s=s.replace(old2,new2)
open(p,'w').write(s); print('patched')
