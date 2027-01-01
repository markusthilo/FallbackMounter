```
 _____     _ _ _           _   _____             _
|   __|___| | | |_ ___ ___| |_|     |___ _ _ ___| |_ ___ ___
|   __| .'| | | . | .'|  _| '_| | | | . | | |   |  _| -_|  _|
|__|  |__,|_|_|___|__,|___|_,_|_|_|_|___|___|_|_|_| |___|_|
```

Read-only mounter for raw disks, live block devices, and forensic images. The program is free software under the GNU General Public License, version 2 or later. The PRONOM signature file is not part of that grant; it stays under the Open Government Licence, as described in `LICENSE`.
`fallbackmounter mount image` mounts every mountable partition on its own mount point under `/run/media`. The image name is the file name. An EWF suffix such as `.E01` is removed:

```
/run/media/diskp1          partition 1 of disk.E01
/run/media/diskp2          partition 2 of disk.E01
/run/media/disk.raw        reconstructed raw image
/run/media/disk_info.txt
/run/media/disk_info.json
```

A raw file such as `disk.img` keeps that suffix, so the first partition is `disk.imgp1`.

`fallbackmounter mount image target_dir` mounts every mountable partition as `target_dir/<image-name>p1`, `target_dir/<image-name>p2`, and so on. The last argument is the target directory when it is an empty directory. `target_dir` and missing parent directories are created if needed.

`fallbackmounter mount -m image1 image2 image3` mounts several images as one session. `fallbackmounter mount --multi image1 image2 target_dir` does the same when the last argument is an empty directory. Linux RAID members and LVM physical volumes are found on every image and rebuilt together.

`fallbackmounter mount -p p1,ntfs image` mounts the first partition in the partition table as NTFS. `fallbackmounter mount -p p1,auto image` mounts only the first partition and detects its type. `--part` is the same option as `-p`. `fallbackmounter mount -p 2048,fat32 image` mounts the bytes at offset 2048 as FAT32, which is `vfat`. The offset may be decimal bytes, hexadecimal such as `0x800`, or a 512-byte block such as `b20`. `-p` may be repeated. On `--multi`, `i1p1` is partition 1 of the first image and `i2p1` is partition 1 of the second image: `fallbackmounter mount --multi --part i1p1,fat32 --part i2p1,ntfs image1 image2`.

Partition numbers follow the partition table, in the same way `/dev/sda1` is partition 1. A filesystem image with no partition table is mounted at `p1`. Swap, extended containers, and unrecognized regions are reported and left unmounted. Mount first rebuilds LVM and RAID and decrypts LUKS and BitLocker. After those layers are open, every remaining mountable partition is mounted unless `-p` selected a subset. NTFS volume shadow copies are rebuilt after the current volume.

An NTFS filesystem that contains volume shadow copies is shown as it is now, and each copy is rebuilt beside it. `p1s1` is the oldest copy on `p1`, then `p1s2`, and so on. The copy is the volume as it was at that time: current data, with the copy-on-write blocks from that snapshot and every newer snapshot put back. Each copy is read through the same mount.

The image is never opened for writing. Device-mapper maps are created read-only. There is no xmount-style write overlay. File and directory contents are read in this process. Kernel filesystem modules are not used for those volumes. Each partition is bind-mounted on its own path. `umount` removes those mounts. Runtime needs the Linux kernel: FUSE, NBD, device-mapper, and bind mounts. The binary carries the readers, crypto, and compression.

## Build

Compile with a C11 compiler, make, and the Linux kernel headers. The result is one binary, `fallbackmounter`. The readers, crypto, compression, archive, and SQLite support are compiled into that binary. Host programs such as `zstd`, `xz`, `7z`, `cryptsetup`, and `lvm` are not required. When a static C library is present, the binary is statically linked. A static binary still carries the builder's C library, so the CPU features and minimum kernel of that library apply. On x86_64 the default compile uses the `x86-64` baseline; `MARCH=native make` builds for the local CPU. Build on the machine that will run the program, or on a machine with the same CPU architecture and a compatible C library. `STATIC=0 make` links against the local shared C library. Mount, export, and unmount need root. Runtime needs the Linux kernel interfaces FUSE, NBD, device-mapper, and bind mounts. Kernel filesystem modules, libext2fs, libntfs-3g, apfs-fuse, and dislocker are not used. `gzip` compresses the installed man page when it is present.

On Arch, Debian, Ubuntu, Fedora, openSUSE, or Alpine, this installs the compiler and Linux headers, then compiles:

```sh
./make-bin.sh --deps
```

`./make-bin.sh --deb` does the same compile and writes `dist/fallbackmounter_<version>_<arch>.deb`. That step needs `dpkg-deb`. A hyphen in the program version becomes `~` in the Debian version, so `0.2.0-alpha` is packaged as `0.2.0~alpha-1`. Install that package with `sudo apt install ./dist/fallbackmounter_*.deb`. The Debian package has no runtime Depends. The Arch package is `packaging/arch/PKGBUILD`.

Arch Linux:

```sh
sudo pacman -S base-devel gzip
make
sudo make install
```

Debian stable and Ubuntu:

```sh
sudo apt install build-essential linux-libc-dev gzip
make
sudo make install
```

Fedora:

```sh
sudo dnf install gcc make glibc-static kernel-headers gzip
make
sudo make install
```

Alpine:

```sh
sudo apk add build-base linux-headers gzip
make
sudo make install
```

`./scripts/check-deps.sh` reports the compiler, make, and Linux headers. `fallbackmounter doctor` reports the kernel interfaces, the PRONOM signature file, and the in-tree readers.

```sh
./make-bin.sh --pronom
```

downloads the PRONOM binary signature file from <https://pronom.nationalarchives.gov.uk/binary-signature.xml> into `share/pronom-binary-signature.xml`, then compiles. The downloaded file is stored as published. `curl` or `wget` is used. `--deps` and `--test` can be combined with it.

To install the binary, the man page, and the PRONOM file on the host:

```sh
./make-bin.sh
sudo ./install-linux.sh
```

That puts `fallbackmounter` in `/usr/bin`, the man page in `/usr/share/man`, and the PRONOM signature file, its notice, `LICENSE`, and `DISCLAIMER` in `/usr/share/fallbackmounter`. `sudo make install` installs the same files under `/usr/local`. `PREFIX` and `DESTDIR` work as usual (`PREFIX=/usr/local sudo ./install-linux.sh`).

Arch AUR: `packaging/arch/PKGBUILD` is a `fallbackmounter-git` package (`makepkg -si` from that directory after the PKGBUILD is on the AUR). Build dependencies are `git`, `gcc`, `make`, `gzip`, and `linux-api-headers`. Runtime package dependencies are empty: the binary is statically linked, and the host kernel provides FUSE, NBD, device-mapper, and bind mounts. When you want to publish: `./packaging/arch/push-aur.sh` (`--dry-run` prepares the files and does not push). Debian and Ubuntu: `./make-bin.sh --deb`, then `sudo apt install ./dist/fallbackmounter_*.deb`.

## Run

With no arguments on a terminal, an arrow-key session opens. It browses for an image or a block device, probes the partition table, mounts the selection, or exports a copy. An image chosen for probing, mounting, or export is the source offered on the other screens. After a probe, and from the mount screen once the image has been probed, it offers to save that description as text, JSON, or password hashes. The suggested file is `info.txt`, `info.json`, or `hash.txt` in the current directory. The path and the file name can be changed. Saving text, JSON, or password hashes asks before replacing a file that is already there.

```sh
sudo fallbackmounter
sudo fallbackmounter probe disk.E01
fallbackmounter probe -j disk.E01
sudo fallbackmounter mount disk.E01
sudo fallbackmounter mount disk.E01 /mnt/case
sudo fallbackmounter mount -p p1,ntfs disk.E01
sudo fallbackmounter mount -p 2048,fat32 disk.E01
sudo fallbackmounter mount -p p1,auto disk.E01
sudo fallbackmounter mount --multi --part i1p1,fat32 --part i2p1,ntfs disk1.E01 disk2.E01
sudo fallbackmounter mount -p 1M:32M,ext4 disk.E01 /mnt/case
sudo fallbackmounter mount -m disk1.E01 disk2.E01
sudo fallbackmounter mount --multi disk1.E01 disk2.E01 /mnt/case
sudo fallbackmounter mount --passphrase secret disk.E01
sudo fallbackmounter export --pass-list passwords.txt disk.E01 /tmp/export
sudo fallbackmounter export --no-carving disk.E01 /tmp/files
sudo fallbackmounter export --carving-only disk.E01 /tmp/carved
sudo fallbackmounter umount /mnt/case
sudo fallbackmounter umount disk.E01
fallbackmounter doctor
fallbackmounter --self-test
```

Mounting needs root because it maps partitions with device-mapper and `mount`. Probing a disk image does not. The command accepts EWF, raw images, split images, virtual disks, archives, and live block devices. A live disk is opened read-only, and the kernel read-only flag is set before any bytes are read. The source is never opened for writing. `mount -m` mounts several sources together, and RAID, LVM, and dynamic disks are assembled across all of them. Export still takes `IMAGE... TARGETDIR`.

On the text screen, a path is a field first: Tab completes the name, and moves to the next control only when nothing more matches. `[ Browse ]` opens the arrow-key directory list. Actions are buttons written as `[ Mount ]` and `[ Quit ]`, with the label in reverse video while that button is selected. Arrows, Tab, and Shift+Tab move between fields and buttons. Enter confirms. Space toggles a yes/no row or a partition. A click selects, and a second click confirms. The wheel moves the selection. In the directory list, `[ Block devices ]` lists disks and `[ Select directory ]` uses the open directory. The same keys work over SSH and telnet if that terminal has no mouse.

## Images

The files and devices named on the command line are opened as sources. The same formats are also opened when export finds them inside a copied volume.

| Source | How it is read |
| --- | --- |
| EWF / E01, S01, Ex01 | built-in reader, every segment, zlib-compressed chunks |
| raw / dd, including a single filesystem image | direct read |
| split raw (`.001`, `.002`, … or `.aa`, `.ab`, …) | direct read of each segment |
| block device, including a live disk | read-only file descriptor, kernel read-only flag set |
| qcow, qcow2, vmdk, vdi, vhd, vhdx, qed, Parallels, Bochs, dmg | built-in reader |
| ISO 9660 image | read as a raw disk |
| AFF | built-in reader |
| gzip, bzip2, xz, zstd, lz4 | decompressed, then opened as the image inside |
| zip, tar, rar, 7z | extracted. A disk image inside is opened. Otherwise the files are `p1` |
| Xen XVA | the chunk files are joined into a raw disk |

An archive that holds a disk image is opened as that image. An archive of ordinary files is one volume, `p1`, and `raw` is the archive itself. A disk image stored beside other files is the image that is opened. `--passphrase` and `--pass-list FILE` are tried on an encrypted archive as well as on LUKS and BitLocker. A password is requested only when none of those opens it.

## Filesystems

Every served filesystem is read by this program, read-only. Kernel filesystem drivers are not used. The readers follow the public on-disk layouts used by forensic tools such as The Sleuth Kit and libyal: they do not replay a journal, they do not write, and a damaged inode, directory entry, or extent is skipped so the rest of the volume stays readable. `ext2`, `ext3`, and `ext4` read extents and classic block maps. NTFS reads a dirty volume without replaying `$LogFile`, and system files such as `$MFT` stay visible. FAT12, FAT16, FAT32, exFAT, and ISO 9660 (including Joliet) are read by the program itself. ZFS is read by the program itself from a single leaf vdev: compression off, empty, lzjb, gzip, zle, lz4, or zstd, legacy znodes, and system-attribute files and directories, including fatzap directories. Each dataset is published as `p1`, `p1v1`, `p1v2`, and so on. `--zfs-dataset NAME` opens one dataset. Encrypted datasets are identified and not served. APFS reads every unencrypted volume in the container. The first is `p1`, and later volumes are `p1v1`, `p1v2`, and so on. `--apfs-volume NAME` opens one volume. The FUSE mount is `ro,nosuid,nodev,noexec`.

XFS, F2FS, JFS, SquashFS, and Minix are read by the program. XFS reads short directories and extent files, including large extent counts and bigtime stamps. F2FS reads inline files and directories and direct block addresses. JFS reads directory B-trees, including names longer than eleven characters, and file extent trees. SquashFS reads gzip, lzma, lzo, xz, lz4, and zstd images, including extended inodes and a fragment tail. Minix reads versions 2 and 3. HFS, HFS+, and HFSX read the catalog B-tree and overflow extents. UDF reads a physical, metadata, or sparable partition. UFS reads UFS1 and UFS2. ReiserFS reads the current tree without replaying the journal. NILFS2 reads the last checkpoint. ReFS is identified and not served. btrfs is read from its default subvolume, including zlib, lzo, and zstd extents, and each other subvolume is published as `p1v1`, `p1v2`, and so on. `--btrfs-subvol NAME` opens one subvolume. Storage Spaces pools are named and left unassembled. If the first sector of an NTFS, FAT32, or exFAT volume is not a boot sector and the backup is intact, a read-only view uses that backup as sector 0 and the image is left unchanged. One volume that cannot be read is recorded in `<image-name>_info.txt` and on standard output; the command fails only when `<image-name>.raw` itself cannot be published. NTFS volume shadow copies are decoded by the program itself and served the same way.

Identification walks from the outside inward, and each opened layer is identified again. Mount first rebuilds LVM and RAID and decrypts LUKS and BitLocker, then mounts the filesystems. LUKS, BitLocker, Linux RAID (including metadata 0.9 and 1.0, whose filesystem signature stays visible), IMSM, DDF, and LVM are taken before the filesystem inside them. A partition table found inside a decrypted volume, an assembled array, or a logical volume is mapped and walked the same way. LUKS and BitLocker are opened read-only by the program. A volume that has a clear key is opened without a password. Each encrypted partition is unlocked on its own: `--key-file` may be repeated and each file is tried on every LUKS volume and as a BitLocker startup key, `--passphrase` may be repeated when the passwords differ, and `--pass-list FILE` reads one password per line and tries each of them on every encrypted volume and on an encrypted archive. A password that opened one volume is tried on the next. Anything still closed asks for that volume's password, and an empty answer skips it. A 48-digit BitLocker value is tried both as a recovery password and as a user password. LVM physical volumes are read by the program, and each logical volume is served read-only. Linux RAID, IMSM, and DDF members are reconstructed read-only from the member bytes, including RAID-5 and RAID-6 with a missing disk, and served as `md0`, `md1`, and so on. `--raid-level`, `--raid-order`, `--chunk`, `--parity-layout`, and `--missing-member` set the geometry when the superblock is damaged. Members discovered inside LUKS or on a logical volume are assembled in a later pass. A Windows dynamic disk is assembled by the program and served as `ldm0`, `ldm1`, and so on. A mirror missing a disk can still be assembled.

## Layout of a session

Each volume is its own mount, and that process keeps running after the command returns. Without a target directory the mounts are `/run/media/<image-name>p1`, `/run/media/<image-name>p2`, and so on. With a target directory they are `target_dir/<image-name>p1`, `target_dir/<image-name>p2`, and so on. An LVM logical volume is `<image-name>p1-<lv>`. Beside those mounts the session publishes `<image-name>.raw`, the reconstructed source, and the info files. Partitions are read-only device-mapper maps on a read-only NBD device, and the filesystem reader in this process reads those devices. A mount cannot stall the kernel the way a loop device on a FUSE file can. Bookkeeping lives in `/run/fallbackmounter/<id>` and is removed by `umount`. `fallbackmounter umount` stops the FUSE process, removes the maps and the decoder, and removes the volume mounts.

`<image-name>_info.txt` and `<image-name>_info.json` describe that mounted image, the volumes that were mounted, and the EWF header metadata (case number, examiner, description, notes, acquisition software and dates, source and subject rows, sector and chunk sizes, and the metadata MD5). One pair is published for each image, together with `<image-name>.raw`. They exist only while the image is mounted. `probe` prints the structure it assumes: partition start and size, the detected content, and the detail it can read without mounting. A partition whose type is not recognized is searched through its first 4 MiB for the start of a filesystem, LVM physical volume, LUKS header, or other volume. A disk image with no partition table is searched the same way, and for an MBR, GPT, GPT backup, or BSD label. The rest of the source is then scanned for lost volumes. `--scan-step BYTES` sets that scan step. The mount then uses the offset where the volume actually begins. `probe -j` prints that structure as JSON. A BitLocker volume is checked for a clear key and for a TPM protector. A user password is written as `$bitlocker$1$` and `$bitlocker$0$`, each on its own line with nothing in front of it. Those lines are repeated under a `passwords:` heading. The text interface can save just that list. A TPM protector and a recovery password have no such line. LUKS1 reports its cipher and active keyslots. The LUKS keyslot material is not copied into the probe. The probe does include a LUKS version, cipher, and UUID, a BitLocker signature, RAID level, UUID, and member count, LVM volume-group and logical-volume names, btrfs labels and subvolume names stored in the root tree, and an NTFS volume-shadow-copy header. RAID members are assembled read-only when the image is mounted. LVM logical volumes are activated read-only.

`-p PART,TYPE` and `--part PART,TYPE` mount one partition or offset as that type. `p1` is the first partition in the partition table. `auto` detects the type. On `--multi`, `i1p1` is partition 1 of the first image. A plain integer is a byte offset, `0x800` is hexadecimal, and `b20` is block 20. `1M`, `2048s`, and `1M:32M` are accepted. `fat32` is `vfat`. A range that starts on a detected partition is still called `pN`; any other range is `o1`, `o2`, and so on.

`export IMAGE... TARGETDIR` copies every readable volume into `TARGETDIR`, including NTFS shadow copies that hold older versions of the files, and does not leave a mount behind. It also writes `TARGETDIR/<md5>_info.txt` and `TARGETDIR/<md5>_info.json` for each image, with the same description and EWF metadata as the mount. The MD5 is the MD5 stored in the EWF metadata. When that MD5 is absent, it is the source MD5. Each volume is written as the original tree under `TARGETDIR/<image-name>/<partition>`. Partition 1 is `<image-name>/p1`, and an NTFS shadow copy is `<image-name>/p1s1`. A name the target directory cannot store is rewritten so the copy still fits, and a hard link or symbolic link the target cannot store is written as a copy or as a file. Mode, owner, and timestamps are applied as far as the target filesystem keeps them. No parallel metadata tree is written. `-c FILE` or `--csv FILE` writes every path and every metadata field the readers expose, including the MD5 and SHA1 of each regular file and symbolic link. `-s FILE` or `--sqlite FILE` writes the same rows to a SQLite database. A path in those files is `<image-name>/<partition>/<path-in-filesystem>`. The `exported` column is the path under `TARGETDIR`. Files larger than 1 GiB are still copied, with both hashes left empty, unless `--maxhashsize` sets another limit (`1M`, `1MiB`, `1G`, `1GiB`, or a byte count). An archive or virtual disk found in a copied volume is left as that file. `-d 1` or `--depth 1` opens it beside the file as `compressed.zip._content_`, or `compressed.zip._content_1` when that directory already exists. `-d 2` opens archives and image files found inside that directory, and each further level opens one more. The default `-d 0` does not dig into any file. A virtual disk is analyzed with the same export as the source image. `-j N` or `--jobs N` uses N worker threads. The default `-j 0` uses one thread per CPU core. By default, export also carves the whole image into `TARGETDIR/<image-name>/carved`, each partition and shadow copy into `TARGETDIR/<image-name>/<partition>.carved`, and each unknown container file into a `.carved` directory beside that file. Carved files are listed in the CSV and SQLite files with type `carved`, the file name, the byte size, the offset in the image, the length, how the end was chosen, the PRONOM identifier, the format name, the signature-file version, and MD5 and SHA1. The hash uses the same size limit as the other files. `--no-carving` copies the files and skips carving. `--carving-only` carves and skips the filesystem copy. Carving scans for PRONOM start signatures. When the signature has an end pattern of at least two bytes, the file is cut at the first match and the scan continues after that file. ZIP local headers are cut at the first end-of-central-directory record. A signature with no usable end is written only when the start pattern is at least six bytes, and then only up to 1 MiB. On a filesystem volume, headers are tested every 512 bytes from the start of that volume. Bytes outside a recognized volume are tested one by one. The signature file is `share/pronom-binary-signature.xml`, published by The National Archives (UK) under the Open Government Licence v3.0. `FALLBACKMOUNTER_PRONOM` or `--signatures` selects another copy. On a terminal, one line on standard output is replaced in place with the percentage, the elapsed time, the estimated time remaining, how many files have been found, and a rotating mark. The directory is created if needed and must be empty. `mount` and `export` take `--passphrase` and `--pass-list`. The program is started as a normal user. Mount, export, and unmount run through sudo. A password is requested only when sudo requires one.

`fallbackmounter doctor` reports the kernel interfaces FUSE, NBD, and device-mapper, the PRONOM signature file, and the in-tree filesystem readers.
