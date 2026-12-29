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

Compile with gcc and make. The result is one binary, `fallbackmounter`. When a static C library is present, that binary is statically linked and runs on another Linux machine whose kernel provides FUSE, NBD, device-mapper, and bind mounts. Mount, export, and unmount need root. Filesystem contents, BitLocker, LUKS, LVM, RAID, LDM, virtual disks, AFF, archives, and compression are read by the program. Kernel filesystem modules, libext2fs, libntfs-3g, apfs-fuse, and dislocker are not used.

On Arch, Debian, Ubuntu, Fedora, openSUSE, or Alpine, this installs the compiler, then compiles:

```sh
./make-bin.sh --deps
```

`./make-bin.sh --deb` does the same compile and writes `dist/fallbackmounter_<version>_<arch>.deb`. Install that package with `sudo apt install ./dist/fallbackmounter_*.deb`. The Arch package is `packaging/arch/PKGBUILD`.

Arch Linux:

```sh
sudo pacman -S base-devel
make
sudo make install
```

Debian stable and Ubuntu:

```sh
sudo apt install build-essential
make
sudo make install
```

Fedora:

```sh
sudo dnf install gcc make glibc-static
make
sudo make install
```

`./scripts/check-deps.sh` reports the compiler. `fallbackmounter doctor` reports the kernel interfaces and the in-tree readers.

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

Arch AUR: `packaging/arch/PKGBUILD` is a `fallbackmounter-git` package (`makepkg -si` from that directory after the PKGBUILD is on the AUR). Runtime package dependencies are empty: the binary is statically linked, and the host kernel provides FUSE, NBD, device-mapper, and bind mounts. When you want to publish: `./packaging/arch/push-aur.sh` (`--dry-run` prepares the files and does not push). Debian and Ubuntu: `./make-bin.sh --deb`, then `sudo apt install ./dist/fallbackmounter_*.deb`.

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

Every served filesystem is read by this program, read-only. Kernel filesystem drivers are not used. The readers follow the public on-disk layouts used by forensic tools such as The Sleuth Kit and libyal: they do not replay a journal, they do not write, and a damaged inode, directory entry, or extent is skipped so the rest of the volume stays readable. `ext2`, `ext3`, and `ext4` read extents and classic block maps. NTFS reads a dirty volume without replaying `$LogFile`, and system files such as `$MFT` stay visible. FAT12, FAT16, FAT32, exFAT, and ISO 9660 (including Joliet) are read by the program itself. ZFS is read by the program itself from a single leaf vdev: compression off, empty, or lz4, and legacy znodes with microzap directories. Each dataset is published as `p1`, `p1v1`, `p1v2`, and so on. `--zfs-dataset NAME` opens one dataset. A file that uses system attributes is skipped rather than shown with the wrong contents. This reader was checked against a pool image built for it. It was not checked against a pool created by OpenZFS. APFS reads every unencrypted volume in the container. The first is `p1`, and later volumes are `p1v1`, `p1v2`, and so on. `--apfs-volume NAME` opens one volume. The FUSE mount is `ro,nosuid,nodev,noexec`.

XFS, F2FS, JFS, SquashFS, and Minix are read by the program. XFS reads short directories and extent files, including large extent counts and bigtime stamps. F2FS reads inline files and directories and direct block addresses. JFS reads a directory stored in the inode and a file extent stored in the inode; a name is taken from its low byte. SquashFS reads a gzip image, including a fragment tail. Minix reads versions 2 and 3. HFS and HFS+ read the catalog B-tree and the first extents of each fork. UDF reads a physical, metadata, or sparable partition. UFS reads UFS1 and UFS2. ReiserFS reads the current tree without replaying the journal. NILFS2 reads the last checkpoint. ReFS is identified and not served. btrfs is read from its default subvolume, and each other subvolume is published as `p1v1`, `p1v2`, and so on. `--btrfs-subvol NAME` opens one subvolume. Storage Spaces pools are named and left unassembled. If the first sector of an NTFS, FAT32, or exFAT volume is not a boot sector and the backup is intact, a read-only view uses that backup as sector 0 and the image is left unchanged. One volume that cannot be read is recorded in `<image-name>_info.txt` and on standard output; the command fails only when `<image-name>.raw` itself cannot be published. NTFS volume shadow copies are decoded by the program itself and served the same way.

Identification walks from the outside inward, and each opened layer is identified again. Mount first rebuilds LVM and RAID and decrypts LUKS and BitLocker, then mounts the filesystems. LUKS, BitLocker, Linux RAID (including metadata 0.9 and 1.0, whose filesystem signature stays visible), IMSM, DDF, and LVM are taken before the filesystem inside them. A partition table found inside a decrypted volume, an assembled array, or a logical volume is mapped and walked the same way. LUKS and BitLocker are opened read-only by the program. A volume that has a clear key is opened without a password. Each encrypted partition is unlocked on its own: `--key-file` may be repeated and each file is tried on every LUKS volume and as a BitLocker startup key, `--passphrase` may be repeated when the passwords differ, and `--pass-list FILE` reads one password per line and tries each of them on every encrypted volume and on an encrypted archive. A password that opened one volume is tried on the next. Anything still closed asks for that volume's password, and an empty answer skips it. A 48-digit BitLocker value is tried both as a recovery password and as a user password. LVM physical volumes are read by the program, and each logical volume is served read-only. Linux RAID, IMSM, and DDF members are reconstructed read-only from the member bytes, including RAID-5 and RAID-6 with a missing disk, and served as `md0`, `md1`, and so on. `--raid-level`, `--raid-order`, `--chunk`, `--parity-layout`, and `--missing-member` set the geometry when the superblock is damaged. Members discovered inside LUKS or on a logical volume are assembled in a later pass. A Windows dynamic disk is assembled by the program and served as `ldm0`, `ldm1`, and so on. A mirror missing a disk can still be assembled.

## Layout of a session

Each volume is its own mount, and that process keeps running after the command returns. Without a target directory the mounts are `/run/media/<image-name>p1`, `/run/media/<image-name>p2`, and so on. With a target directory they are `target_dir/<image-name>p1`, `target_dir/<image-name>p2`, and so on. An LVM logical volume is `<image-name>p1-<lv>`. Beside those mounts the session publishes `<image-name>.raw`, the reconstructed source, and the info files. Partitions are read-only device-mapper maps on a read-only NBD device, and the filesystem reader in this process reads those devices. A mount cannot stall the kernel the way a loop device on a FUSE file can. Bookkeeping lives in `/run/fallbackmounter/<id>` and is removed by `umount`. `fallbackmounter umount` stops the FUSE process, removes the maps and the decoder, and removes the volume mounts.

`<image-name>_info.txt` and `<image-name>_info.json` describe that mounted image, the volumes that were mounted, and the EWF header metadata (case number, examiner, description, notes, acquisition software and dates, source and subject rows, sector and chunk sizes, and the metadata MD5). One pair is published for each image, together with `<image-name>.raw`. They exist only while the image is mounted. `probe` prints the structure it assumes: partition start and size, the detected content, and the detail it can read without mounting. A partition whose type is not recognized is searched through its first 4 MiB for the start of a filesystem, LVM physical volume, LUKS header, or other volume. A disk image with no partition table is searched the same way, and for an MBR, GPT, GPT backup, or BSD label. The rest of the source is then scanned for lost volumes. `--scan-step BYTES` sets that scan step. The mount then uses the offset where the volume actually begins. `probe -j` prints that structure as JSON. A BitLocker volume is checked for a clear key and for a TPM protector. A user password is written as `$bitlocker$1$` and `$bitlocker$0$`, each on its own line with nothing in front of it. Those lines are repeated under a `passwords:` heading. The text interface can save just that list. A TPM protector and a recovery password have no such line. LUKS1 reports its cipher and active keyslots. The LUKS keyslot material is not copied into the probe. The probe does include a LUKS version, cipher, and UUID, a BitLocker signature, RAID level, UUID, and member count, LVM volume-group and logical-volume names, btrfs labels and subvolume names stored in the root tree, and an NTFS volume-shadow-copy header. RAID members are assembled read-only when the image is mounted. LVM logical volumes are activated read-only.

`-p PART,TYPE` and `--part PART,TYPE` mount one partition or offset as that type. `p1` is the first partition in the partition table. `auto` detects the type. On `--multi`, `i1p1` is partition 1 of the first image. A plain integer is a byte offset, `0x800` is hexadecimal, and `b20` is block 20. `1M`, `2048s`, and `1M:32M` are accepted. `fat32` is `vfat`. A range that starts on a detected partition is still called `pN`; any other range is `o1`, `o2`, and so on.

`export IMAGE... TARGETDIR` copies every readable volume into `TARGETDIR`, including NTFS shadow copies that hold older versions of the files, and does not leave a mount behind. It also writes `TARGETDIR/<md5>_info.txt` and `TARGETDIR/<md5>_info.json` for each image, with the same description and EWF metadata as the mount. The MD5 is the MD5 stored in the EWF metadata. When that MD5 is absent, it is the source MD5. Partition 1 is `TARGETDIR/<md5>_content_p1`, partition 2 is `<md5>_content_p2`, and an NTFS shadow copy is `<md5>_content_p1s1`. `<md5>_meta_p1` and the rest repeat that tree as JSON. A volume assembled from more than one image uses `span_content_md0` and `span_meta_md0`. A directory stays a directory. A file or link of the same name contains JSON instead of the original bytes. That JSON has the path in the original filesystem, the type (`file`, `link`, `directory` is not given its own file), mode, permissions, owner, size, link count, inode, device id, block count, timestamps, and the filesystem fields the reader could see. A regular file and a symbolic link also have MD5 and SHA1 of their contents. Files larger than 1 GiB are still copied, with both hashes left empty, unless `--maxhashsize` sets another limit (`1M`, `1MiB`, `1G`, `1GiB`, or a byte count). The JSON keeps the original mode, owner, and timestamps. An archive or virtual disk found in a copied volume is opened beside that file. `compressed.zip` produces `compressed.zip.content`, or `compressed.zip.content1` when that directory already exists. Archives inside it are opened the same way, 16 levels deep unless `--depth` sets another limit. A virtual disk is analyzed with the same export as the source image. This work uses one thread per processor, leaving one core free when more than two are present, and never more than 32. `--jobs N` uses N threads instead. The files and directories under `<md5>_content_*` and `<md5>_meta_*` are owned by the user who started the program. That user can enter every directory, read and write the files, and remove the tree. No file is executable. Access and modification times are copied from the source. By default, export also carves the whole image into `TARGETDIR/<md5>_content_carved`, each partition and shadow copy into `TARGETDIR/<md5>_content_p1_carved` and the matching names, and each unknown container file into a `.carved` directory beside that file. `<md5>_meta_carved` and the other meta directories repeat those names as JSON. That JSON has the file name, the byte size, the offset in the image, the length, how the end was chosen, the PRONOM identifier, the format name, the signature-file version, and MD5 and SHA1. The hash uses the same size limit as the other files. `--no-carving` copies the files and skips carving. `--carving-only` carves and skips the filesystem copy. Carving scans for PRONOM start signatures. When the signature has an end pattern of at least two bytes, the file is cut at the first match and the scan continues after that file. ZIP local headers are cut at the first end-of-central-directory record. A signature with no usable end is written only when the start pattern is at least six bytes, and then only up to 1 MiB. On a filesystem volume, headers are tested every 512 bytes from the start of that volume. Bytes outside a recognized volume are tested one by one. The signature file is `share/pronom-binary-signature.xml`, published by The National Archives (UK) under the Open Government Licence v3.0. `FALLBACKMOUNTER_PRONOM` or `--signatures` selects another copy. On a terminal, one line on standard output is replaced in place with the percentage, the elapsed time, the estimated time remaining, how many files have been found, and a rotating mark. The directory is created if needed and must be empty. `mount` and `export` take `--passphrase` and `--pass-list`. The program is started as a normal user. Mount, export, and unmount run through sudo. A password is requested only when sudo requires one.

`fallbackmounter doctor` reports the kernel interfaces FUSE, NBD, and device-mapper, and the in-tree filesystem readers.
