# Moves the game's exe to another base address with its own relocation table, so that on the 3DS guest addresses can be
# real addresses. usage: rebase.py popTB.exe functions.tsv NEWBASE out.exe out.tsv   (the output is derived from the game)
import sys, struct, pefile
src, tsv, base, out, otsv = sys.argv[1:]; base = int(base, 16)
pe = pefile.PE(src); d = base - pe.OPTIONAL_HEADER.ImageBase
b = bytearray(open(src, 'rb').read()); n = 0
for blk in pe.DIRECTORY_ENTRY_BASERELOC:
    for e in blk.entries:
        if e.type == 0: continue
        assert e.type == 3, e.type
        o = pe.get_offset_from_rva(e.rva)
        struct.pack_into('<I', b, o, (struct.unpack_from('<I', b, o)[0] + d) & 0xffffffff); n += 1
struct.pack_into('<I', b, pe.OPTIONAL_HEADER.get_field_absolute_offset('ImageBase'), base)
open(out, 'wb').write(b)
with open(otsv, 'w') as f:
    for l in open(tsv):
        p = l.rstrip('\n').split('\t'); p[0] = '%08x' % (int(p[0], 16) + d); f.write('\t'.join(p) + '\n')
print('%d relocations, base %x' % (n, base))
