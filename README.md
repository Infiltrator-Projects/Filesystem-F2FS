# Filesystem-F2FS

## Offline engineering handbook

The [F2FS handbook](docs/F2FS.pdf) explores **Checkpoints, node IDs and segments**. Its 37 pages include a worked image, annotated source, field tables, I/O traces, recovery exercises and a linked index.

The lab pins the provider source at [db68513b7494](https://github.com/Infiltrator-Projects/Filesystem-F2FS/tree/db68513b7494a364d3cbb8be7eeb49e2cec99c02). It exercises the stated geometry. The project’s qualification limits still apply.

Save the original PDF and extract the attached `workshop.zip`. With the Linux development tools listed in the lab, run these commands from the checkout root using a fresh study directory.

```sh
mkdir study
pdfdetach -save 1 -o study/workshop.zip docs/F2FS.pdf
cd study
unzip -q workshop.zip
sh run.sh
python3 construct.py empty
python3 construct.py example
cmp example.img specimen.img
```

The Python constructors use the recorded sector placements for this example. The separate compiled exercise calculates the layout through the formatter. Both work on new regular files without network access. See `START.txt` and `ORIGIN` in the attachment for prerequisites and source revisions.

## Mandatory original operating-system compatibility

**Modern implementation; original filesystem behaviour; complete native compatibility.** This is a binding engineering requirement for this provider, not a claim that qualification is already complete.

- The authoritative target is the original on-disk format and the original operating system(s) for each supported historical version and variant. Use original specifications, manuals, reference implementations and observed original-system behaviour; a modern driver or utility is an independent oracle, not a substitute for the original system.
- Media created or modified by the Common V2 provider must be recognised and usable by the original system, and original-system media must be usable by the provider. Verify bidirectional creation, reading, writing, modification, remounting and native checking/repair wherever applicable. For non-file formats, apply the equivalent native lifecycle and semantics.
- Preserve native signatures, structures, allocation rules, metadata, names, limits, feature flags, ordering, recovery semantics and variant boundaries. Implement every applicable original feature; do not invent unsupported features or silently substitute another format. Default to the original-compatible profile; later legitimate native variants must be explicitly selected where necessary.
- Better algorithms, caching, memory management, indexing, allocation and defragmentation are encouraged only when their externally observable behaviour and resulting media remain fully compatible. No private on-disk journals, reserved-field markers, proprietary extensions or modernised format semantics. Do not consume reserved space contrary to original rules.
- The production implementation remains the canonical Common V2 shared object; no kernel VFS/FUSE, external formatter or alternate production engine may substitute for it. External implementations may be used as independent test oracles only.
- Qualification must include original-system interoperability on genuine hardware or an authentic original OS running in emulation/virtualisation, including both media origins, native limits and variants, and applicable native recovery/maintenance. Record OS/version, geometry, exact source revision, operations, evidence and limitations. Modern-tool exchange, internal tests, packaging, and publication are separate evidence; none alone establishes original-system parity. Never weaken tests or report unsupported operations as successful.
- Treat any discovered incompatibility as a defect, even after a stable release. Keep implementation completion, original-system interoperability and release status distinct; explicitly record unverified scope and do not claim full compatibility before it is demonstrated.


Read-only BOOT sessions can open a stable, clean image without requesting the writer’s exclusive lock. All updates still require exclusive access and durable writes. A shared read-only session does not coordinate with an external writer.

Version 0.2 adds offline formatting and file mutation on conventional single-device F2FS volumes. The writer accepts 128 MiB through 2 GiB in 2 MiB increments, 512 or 4096 byte host sectors and 4 KiB filesystem blocks. The root directory allocates eight-byte name slots by encoded length. Printable ASCII names can be up to 255 bytes. Inode, direct and indirect nodes share the active NAT page. File size depends on available data and metadata space, with 48 runs per file.

The reader follows inode data, direct nodes and both single-indirect trees. Writes require a durable exclusive host and exact agreement between the mounted namespace, checkpoint accounting, NAT, SIT, reverse ownership summaries and node identities. File replacement allocates fresh blocks. A new checkpoint pair becomes eligible only after its shadow metadata, data and summaries reach durable storage. Explicit recovery rebuilds an incomplete alternate checkpoint from the surviving generation. Mounting uses the exact pages that passed CRC verification. An I/O error during checkpoint selection stops the mount. The writer also refuses conflicting commit pages with valid CRCs, tied generations with different contents and generations exactly half the counter range apart.

The tests exercise foreign mkfs.f2fs and sload.f2fs media, independent raw extent reads, binary data on both sector sizes, all four interrupted flushes under two policies and fsck.f2fs on disposable copies. The package test checks all 16 payloads, fragmentation, free space after relocation and process restart. These external tools are test dependencies only. The module remains a single freestanding Common V2 ELF.

This release does not cover arbitrary foreign writes, encryption, compression, multi-device or zoned media, double-indirect file data, general roll-forward replay, physical boot or a full native operating-system exchange.

The package installs `/System/Libraries/Filesystems/F2FS.so` and `/System/Resources/Manuals/Filesystems/F2FS.pdf`. [Historical read qualification](https://github.com/Infiltrator-Projects/Filesystem-F2FS/actions/runs/46131738008) and [earlier release](https://github.com/Infiltrator-Projects/Filesystem-F2FS/releases/tag/v0.1.1).

[Manual](docs/F2FS.pdf) · [Technical reference](docs/F2FS-TECHNICAL-REFERENCE.md) · [Migration status](MIGRATION_STATUS.md) · [Common V2](https://github.com/Infiltrator-Projects/Libraries)
