import sys
emu, sif = sys.argv[1], sys.argv[2]
# ---------------- IOP emulator ----------------
s=open(emu).read()
if 'kSifTransferKindEeCommand' in s: print('emu already')
else:
    # 1) second argument for scheduled guest callbacks
    old='''        struct ScheduledGuestCallback
        {
            uint32_t function = 0u;
            uint32_t gp = 0u;
            uint32_t argument = 0u;
        };'''
    new='''        struct ScheduledGuestCallback
        {
            uint32_t function = 0u;
            uint32_t gp = 0u;
            uint32_t argument = 0u;
            uint32_t argument2 = 0u;
        };

        // EE -> IOP SIF commands (user handlers registered with sifcmd sceSifAddCmdHandler).
        struct IopSifCmdHandler
        {
            uint32_t function = 0u;
            uint32_t data = 0u;
            uint32_t gp = 0u;
        };
        std::map<uint32_t, IopSifCmdHandler> sifCmdHandlers;
        uint32_t sifCmdPacketArea = 0u;
        uint32_t sifCmdPacketSlot = 0u;'''
    assert s.count(old)==1, 'struct'; s=s.replace(old,new)
    old='''                        (void)callFunction(callback.function,
                                           callback.argument,
                                           0u,'''
    new='''                        (void)callFunction(callback.function,
                                           callback.argument,
                                           callback.argument2,'''
    assert s.count(old)==1, 'callFunction'; s=s.replace(old,new)
    # 2) record sceSifAddCmdHandler (10) / sceSifRemoveCmdHandler (11) before the bridge's no-op handling
    old='''            if (iequals(call.library, "sifcmd"))
            {
                return rpc.dispatchSifCmdImport(call.ordinal, cpu)'''
    new='''            if (iequals(call.library, "sifcmd") && (call.ordinal == 10u || call.ordinal == 11u))
            {
                const uint32_t cid = cpu.gpr[4] & 0x7FFFFFFFu;
                if (call.ordinal == 10u)
                    sifCmdHandlers[cid] = IopSifCmdHandler{cpu.gpr[5], cpu.gpr[6], cpu.gpr[28]};
                else
                    sifCmdHandlers.erase(cid);
                setV0(0u);
                return ImportDisposition::Handled;
            }
            if (iequals(call.library, "sifcmd"))
            {
                return rpc.dispatchSifCmdImport(call.ordinal, cpu)'''
    assert s.count(old)==1, 'sifcmd'; s=s.replace(old,new)
    # 3) delivery helper inside Impl (place before servicePendingGuestCallbacks)
    old='''        void servicePendingGuestCallbacks()
        {'''
    new='''        // Copy an EE command packet into IOP RAM and run the module's handler as the SIF interrupt would.
        void deliverEeSifCommand(uint32_t eePacket, uint32_t cid, uint32_t size)
        {
            constexpr uint32_t kMaxPacket = 128u;
            constexpr uint32_t kSlots = 16u;
            const auto handler = sifCmdHandlers.find(cid & 0x7FFFFFFFu);
            if (handler == sifCmdHandlers.end() || handler->second.function == 0u || size < 16u || size > kMaxPacket)
            {
                log(LogLevel::Info, "[IOP] EE SIF cmd " + std::to_string(cid) + " has no IOP handler");
                return;
            }
            if (sifCmdPacketArea == 0u)
                sifCmdPacketArea = memory.allocate(kMaxPacket * kSlots, 64u);
            if (sifCmdPacketArea == 0u)
                return;
            std::array<uint8_t, kMaxPacket> packet{};
            if (!host.readGuest(eePacket, packet.data(), size))
                return;
            const uint32_t iopPacket = sifCmdPacketArea + (sifCmdPacketSlot++ % kSlots) * kMaxPacket;
            if (!memory.writeRam(iopPacket, packet.data(), size))
                return;
            pendingGuestCallbacks.emplace(totalCycles + 64u,
                                          ScheduledGuestCallback{handler->second.function, handler->second.gp,
                                                                 iopPacket, handler->second.data});
        }

        void servicePendingGuestCallbacks()
        {'''
    assert s.count(old)==1, 'service'; s=s.replace(old,new)
    # 4) route the new transfer kind
    old='''    void IopEmulator::onSifTransfer(const SifTransfer &transfer)
    {
        m_impl->rpc.onSifTransfer(transfer);
    }'''
    new='''    void IopEmulator::onSifTransfer(const SifTransfer &transfer)
    {
        constexpr uint32_t kSifTransferKindEeCommand = 2u; // source=EE packet, destination=cid, size=packet size
        if (static_cast<uint32_t>(transfer.kind) == kSifTransferKindEeCommand)
        {
            m_impl->deliverEeSifCommand(transfer.sourceAddress, transfer.destinationAddress, transfer.size);
            return;
        }
        m_impl->rpc.onSifTransfer(transfer);
    }'''
    assert s.count(old)==1, 'onSifTransfer'; s=s.replace(old,new)
    for inc in ('#include <map>','#include <array>','#include <string>'):
        if inc not in s: s=inc+'\n'+s
    open(emu,'w').write(s); print('emu patched')
# ---------------- EE SIF stub ----------------
t=open(sif).read()
if 'kSifTransferKindEeCommand' in t: print('sif already')
else:
    old='''        setReturnS32(ctx, 1);
    }

    namespace
    {
        struct Ps2SifDmaTransfer'''
    new='''        // Deliver the packet itself to the IOP module that registered this command id.
        {
            const uint32_t cid = getRegU32(ctx, 4);
            const uint32_t packetAddr = getRegU32(ctx, 5);
            const uint32_t packetSize = getRegU32(ctx, 6);
            if (runtime && packetAddr != 0u && packetSize >= 16u && packetSize <= 128u)
            {
                // SIF command header: size | extra size << 8, extra destination, command id
                const uint32_t header0 = (packetSize & 0xFFu) | (size << 8u);
                if (uint8_t *p = getMemPtr(rdram, packetAddr))
                {
                    std::memcpy(p + 0, &header0, 4);
                    std::memcpy(p + 4, &dstAddr, 4);
                    std::memcpy(p + 8, &cid, 4);
                }
                constexpr uint32_t kSifTransferKindEeCommand = 2u;
                PS2IopTransport::notifyTransfer(runtime, rdram, {
                                                                    static_cast<ps2x::iop::SifTransferKind>(kSifTransferKindEeCommand),
                                                                    ps2x::iop::SifTransferPhase::AfterCopy,
                                                                    packetAddr,
                                                                    cid,
                                                                    packetSize,
                                                                });
            }
        }
        setReturnS32(ctx, 1);
    }

    namespace
    {
        struct Ps2SifDmaTransfer'''
    assert t.count(old)==1, 'sif anchor'; t=t.replace(old,new)
    open(sif,'w').write(t); print('sif patched')
