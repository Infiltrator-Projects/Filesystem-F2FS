# F2FS Common V2 migration

Version 0.2 adds offline formatting and file mutation on conventional single-device F2FS volumes. The writer accepts 128 MiB through 2 GiB in 2 MiB increments, 512 or 4096 byte host sectors and 4 KiB filesystem blocks. The supported layout has a single root directory, 20 regular files, 63-byte printable ASCII names, 64 MiB per file and up to 48 runs per file.

The reader follows inode data, direct nodes and both single-indirect trees. Writes require a durable exclusive host and exact agreement between the mounted namespace, checkpoint accounting, NAT, SIT, reverse ownership summaries and node identities. File replacement allocates fresh blocks. A new checkpoint pair becomes eligible only after its shadow metadata, data and summaries reach durable storage. Explicit recovery rebuilds an incomplete alternate checkpoint from the surviving generation.

The tests exercise foreign mkfs.f2fs and sload.f2fs media, independent raw extent reads, binary data on both sector sizes, all four interrupted flushes under two policies and fsck.f2fs on disposable copies. The package test checks all 16 payloads, fragmentation, free space after relocation and process restart. These external tools are test dependencies only. The module remains a single freestanding Common V2 ELF.

This release does not cover arbitrary foreign writes, encryption, compression, multi-device or zoned media, double-indirect file data, general roll-forward replay, physical boot or a full native operating-system exchange.
