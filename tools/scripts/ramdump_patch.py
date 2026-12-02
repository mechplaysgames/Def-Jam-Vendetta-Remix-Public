import sys
p=sys.argv[1]; s=open(p).read()
if 'PS2X_DUMP_RAM' in s: print('already'); raise SystemExit
old='''    UnloadTexture(frameTex);
    CloseWindow();

    RUNTIME_LOG("[run] exiting loop");
}'''
new='''    UnloadTexture(frameTex);
    CloseWindow();

    // Optional: PS2X_DUMP_RAM=/path/ram.bin writes the 32 MB EE RAM on exit for offline inspection.
    if (const char *dumpPath = std::getenv("PS2X_DUMP_RAM"); dumpPath && dumpPath[0] != '\\0')
    {
        if (uint8_t *ram = m_memory.getRDRAM())
        {
            std::ofstream dump(dumpPath, std::ios::binary | std::ios::trunc);
            dump.write(reinterpret_cast<const char *>(ram), PS2_RAM_SIZE);
            std::cerr << "[run] dumped EE RAM to " << dumpPath << (dump ? "" : " (FAILED)") << std::endl;
        }
    }

    RUNTIME_LOG("[run] exiting loop");
}'''
assert s.count(old)==1; s=s.replace(old,new); open(p,'w').write(s); print('patched')
