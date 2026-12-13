/* SKRN v1, little endian, 32 bytes. Loaded at __kernel_start. */
.skrn : {
  BYTE(0x53) BYTE(0x4b) BYTE(0x52) BYTE(0x4e)
  SHORT(1)
  SHORT(__skrn_arch)
  LONG(32)
  LONG(__skrn_file_end - __kernel_start)
  LONG(__kernel_end - __kernel_start)
  LONG(__kernel_start)
  LONG(__skrn_entry)
  LONG(__skrn_flags)
}
ASSERT(SIZEOF(.skrn) == 32, "invalid SKRN header size")
