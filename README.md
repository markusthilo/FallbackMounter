```
 _____     _ _ _           _   _____             _
|   __|___| | | |_ ___ ___| |_|     |___ _ _ ___| |_ ___ ___
|   __| .'| | | . | .'|  _| '_| | | | . | | |   |  _| -_|  _|
|__|  |__,|_|_|___|__,|___|_,_|_|_|_|___|___|_|_|_| |___|_|
```

Read-only mounter for raw disks, block devices, and forensic images. The program is free software under the GNU General Public License, version 2 or later. The PRONOM signature file is not part of that grant; it stays under the Open Government Licence, as described in `LICENSE`.
Point it at an image and a directory. That directory is the mount. While it is mounted it contains:

```
mount-target/MD5.raw    immutable raw view of that image
mount-target/p1     partition 1, read in userspace
mount-target/p2     partition 2, read in userspace
```

Partition numbers follow the partition table, in the same way `/dev/sda1` is partition 1. A filesystem image with no partition table is mounted at `p1`. Swap, extended containers, and unrecognized regions are reported and left unmounted.

An NTFS filesystem that contains volume shadow copies is shown as it is now, and each copy is rebuilt beside it. `p1s1` is the oldest copy on `p1`, then `p1s2`, and so on. The copy is the volume as it was at that time: current data, with the copy-on-write blocks from that snapshot and every newer snapshot put back. Each copy is read through the same mount.

The image is never opened for writing. Loop devices and device-mapper maps are created read-only, and `blkid` is run with `-p -c /dev/null` so it does not consult a cache. There is no xmount-style write overlay. File and directory contents are read in this process and served by the one FUSE mount. Kernel filesystem modules are not used for those volumes. `MD5.raw`, the partition directories, and the info files are entries in the mount. They are not stored in the directory. `MD5.raw` rejects writes and reports the immutable attribute. `umount` removes the mount and leaves the directory empty.

## Build

The program links libfuse 3, zlib, libext2fs, and libntfs-3g. Mounting also needs `dmsetup` and `mount`, `losetup`, and `blkid` from util-linux. EWF is decoded by the program itself. The result is a single binary, `fallbackmounter`.

On Arch, Debian, Ubuntu, Fedora, openSUSE, or Alpine, this installs those libraries and the packaged external programs, then compiles:

```sh
./make-bin.sh --deps
```

`./make-bin.sh --deb` does the same compile and writes `dist/fallbackmounter_<version>_<arch>.deb`. Install that package with `sudo apt install ./dist/fallbackmounter_*.deb`. The Arch package is `packaging/arch/PKGBUILD`.

Arch Linux, by package name:

```sh
sudo pacman -S base-devel pkgconf fuse3 zlib e2fsprogs ntfs-3g device-mapper libarchive bzip2 xz zstd lz4 qemu-img cryptsetup lvm2 mdadm libldm
make
sudo make install
```

On Arch, `dislocker` and `afflib` are installed by `./make-bin.sh --deps` when the repository that carries them is enabled. The Arch package lists both as optional. `7zip` and `unrar` are in the official repositories and are optional packages as well; `--deps` installs them. Debian, Ubuntu, and Fedora ship `dislocker` and `affuse` in the official repositories, and the Debian package depends on them. The Debian package recommends `7zip` (on Debian 12 that recommendation is `p7zip-full`).

Debian stable and Ubuntu, by package name:

```sh
sudo apt install build-essential pkgconf libfuse3-dev zlib1g-dev libext2fs-dev libntfs-3g-dev fuse3 dmsetup util-linux e2fsprogs ntfs-3g libarchive-tools bzip2 xz-utils zstd lz4 qemu-utils cryptsetup lvm2 mdadm ldmtool dislocker afflib-tools
make
sudo make install
```

Fedora, by package name:

```sh
sudo dnf install gcc make pkgconf-pkg-config fuse3-devel zlib-devel e2fsprogs-devel ntfs-3g-devel fuse3 device-mapper util-linux e2fsprogs ntfs-3g bsdtar bzip2 xz zstd lz4 qemu-img cryptsetup lvm2 mdadm libldm dislocker afftools
make
sudo make install
```

| Program | What it is for | Arch | Debian and Ubuntu | Fedora | openSUSE |
| --- | --- | --- | --- | --- | --- |
| libfuse 3 | the mount | `fuse3` | `libfuse3-dev` | `fuse3-devel` | `fuse3-devel` |
| zlib | compressed images and SquashFS | `zlib` | `zlib1g-dev` | `zlib-devel` | `zlib-devel` |
| libext2fs | ext2, ext3, ext4 | `e2fsprogs` | `libext2fs-dev` | `e2fsprogs-devel` | `libext2fs-devel` |
| libntfs-3g | NTFS | `ntfs-3g` | `libntfs-3g-dev` | `ntfs-3g-devel` | `libntfs-3g-devel` or `ntfs-3g-devel` |
| `dmsetup` | read-only partition maps | `device-mapper` | `dmsetup` | `device-mapper` | `device-mapper` |
| `qemu-nbd` | qcow, vmdk, vdi, vhd, vhdx, qed, Parallels, Bochs, dmg | `qemu-img` | `qemu-utils` | `qemu-img` | `qemu-tools` |
| `bsdtar` | zip, tar, rar, 7z, and encrypted zip | `libarchive` | `libarchive-tools` | `bsdtar` | `bsdtar` |
| `bzip2`, `xz`, `zstd`, `lz4` | compressed disk images | `bzip2`, `xz`, `zstd`, `lz4` | `bzip2`, `xz-utils`, `zstd`, `lz4` | the same names | the same names |
| `7z` | 7z and encrypted archives when `bsdtar` cannot open them | `7zip` | `7zip` (Debian 12: `p7zip-full`) | `7zip` | `7zip` |
| `unrar` | encrypted rar when `bsdtar` cannot open it | `unrar` | `unrar`, non-free | when the distribution ships it | when the distribution ships it |
| `affuse` | AFF images | `afflib`, when that repository is enabled | `afflib-tools` | `afftools` | when the distribution ships it |
| `cryptsetup` | LUKS | `cryptsetup` | `cryptsetup` | `cryptsetup` | `cryptsetup` |
| `dislocker` | BitLocker | `dislocker`, when that repository is enabled | `dislocker` | `dislocker` | when the distribution ships it |
| `lvm` | LVM | `lvm2` | `lvm2` | `lvm2` | `lvm2` |
| `mdadm` | Linux RAID, IMSM, DDF | `mdadm` | `mdadm` | `mdadm` | `mdadm` |
| `ldmtool` | Windows dynamic disks | `libldm` | `ldmtool` | `libldm` | when the distribution ships it |
| `apfs-fuse` | APFS | separate program | separate program | separate program | separate program |

`apfs-fuse` is not installed by `./make-bin.sh --deps` and it is not a dependency of the Debian or Arch package. Build it from [apfs-fuse](https://github.com/sgan81/apfs-fuse) and put the `apfs-fuse` binary on `PATH`. XFS, F2FS, JFS, SquashFS, Minix, btrfs, ZFS, FAT, exFAT, and ISO 9660 are read inside this program and do not add a package. A missing optional program is reported when that image or volume is opened, and the other volumes stay available. `./scripts/check-deps.sh` and `fallbackmounter doctor` list what this machine has.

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

Arch AUR: `packaging/arch/PKGBUILD` is a `fallbackmounter-git` package (`makepkg -si` from that directory after the PKGBUILD is on the AUR). Its `depends` are the libraries and the external programs in the table above. `apfs-fuse` stays optional. When you want to publish: `./packaging/arch/push-aur.sh` (`--dry-run` prepares the files and does not push). Debian and Ubuntu: `./make-bin.sh --deb`, then `sudo apt install ./dist/fallbackmounter_*.deb`.

## Run

With no arguments on a terminal, an arrow-key session opens. It browses for an image or a block device, probes the partition table, mounts the selection, or carves files into a directory. An image chosen for probing, mounting, or carving is the source offered on the other screens. After a probe, and from the mount screen once the image has been probed, it offers to save that description as text, JSON, or password hashes. The suggested file is `info.txt`, `info.json`, or `hash.txt` in the current directory. The path and the file name can be changed. Saving text, JSON, or password hashes asks before replacing a file that is already there.

```sh
sudo fallbackmounter
sudo fallbackmounter probe disk.E01
fallbackmounter probe -j disk.E01
sudo fallbackmounter mount disk.E01 /mnt/case
sudo fallbackmounter mount --part 2 disk.E01 /mnt/case
sudo fallbackmounter mount -t ext4 -o 1M:32M disk.E01 /mnt/case
sudo fallbackmounter mount disk1.E01 disk2.E01 /mnt/case
fallbackmounter carve /tmp/carved disk.E01
sudo fallbackmounter umount /mnt/case
fallbackmounter doctor
fallbackmounter --self-test
```

Mounting needs root because it maps partitions with device-mapper and `mount`. Probing an EWF image does not. The command accepts only EWF/E01 (E01, S01, Ex01). Several images are mounted or exported together, and RAID, LVM, and dynamic disks are assembled across all of them.

On the text screen, a path is a field first: Tab completes the name, and moves to the next control only when nothing more matches. `[ Browse ]` opens the arrow-key directory list. Actions are buttons written as `[ Mount ]` and `[ Quit ]`, with the label in reverse video while that button is selected. Arrows, Tab, and Shift+Tab move between fields and buttons. Enter confirms. Space toggles a yes/no row or a partition. A click selects, and a second click confirms. The wheel moves the selection. In the directory list, `[ Block devices ]` lists disks and `[ Select directory ]` uses the open directory. The same keys work over SSH and telnet if that terminal has no mouse.

## Images

The files named on the command line must be EWF/E01. The other formats below are opened only when export finds them inside a copied volume.

| Source | How it is read |
| --- | --- |
| EWF / E01, S01, Ex01 | built-in reader, every segment, zlib-compressed chunks. This is the only command-line source |
| raw / dd, including a single filesystem image | direct read, only inside an exported volume |
| split raw (`.001`, `.002`, … or `.aa`, `.ab`, …) | direct read of each segment |
| block device | read-only file descriptor |
| qcow, qcow2, vmdk, vdi, vhd, vhdx, qed, Parallels, Bochs, dmg | `qemu-nbd --read-only --cache=none`, only inside an exported volume |
| ISO 9660 image | read as a raw disk |
| AFF | `affuse`, when it is installed |
| gzip, bzip2, xz, zstd, lz4 | decompressed, then opened as the image inside |
| zip, tar, rar, 7z | extracted. A disk image inside is opened. Otherwise the files are `p1` |
| Xen XVA | the chunk files are joined into a raw disk |

`qemu-nbd`, `affuse`, `bsdtar`, `7z`, and `unrar` come from the packages in the table under Build. gzip is decompressed by the program. bzip2, xz, zstd, and lz4 use those programs when they are installed. xz uses every core, or `--jobs` when that is set. A 7z archive is unpacked with 7z on several cores. pigz, lbzip2, or pbzip2 are used for gzip and bzip2 when one of them is installed. An archive that holds a disk image is opened as that image. An archive of ordinary files is one volume, `p1`, and `raw` is the archive itself. A disk image stored beside other files is the image that is opened. `--passphrase` and `--pass-list FILE` are tried on an encrypted archive as well as on LUKS and BitLocker. A password is requested only when none of those opens it.

## Filesystems

`ext2`, `ext3`, and `ext4` are read with libext2fs. NTFS is read with libntfs-3g, including a dirty volume, and system files such as `$MFT` stay visible. FAT12, FAT16, FAT32, exFAT, and ISO 9660 (including Joliet) are read by the program itself. ZFS is read by the program itself from a single leaf vdev: compression off, empty, or lz4, and legacy znodes with microzap directories. A file that uses system attributes is skipped rather than shown with the wrong contents. This reader was checked against a pool image built for it. It was not checked against a pool created by OpenZFS. APFS is read with [apfs-fuse](https://github.com/sgan81/apfs-fuse), which is a separate userspace program; the first volume in the container is shown. The FUSE mount is `ro,nosuid,nodev,noexec`.

XFS, F2FS, JFS, SquashFS, and Minix are read by the program. XFS reads short directories and extent files, including large extent counts and bigtime stamps. F2FS reads inline files and directories and direct block addresses. JFS reads a directory stored in the inode and a file extent stored in the inode; a name is taken from its low byte. SquashFS reads a gzip image, including a fragment tail. Minix reads versions 2 and 3. `hfsplus`, `udf`, `nilfs2`, `reiserfs`, `ufs`, and ReFS are identified and not served. btrfs is read from its default subvolume. Storage Spaces pools are named and left unassembled. If the first sector of an NTFS, FAT32, or exFAT volume is not a boot sector and the backup is intact, a read-only view uses that backup as sector 0 and the image is left unchanged. One volume that cannot be read is recorded in `MD5_info.txt` and on standard output; the command fails only when `MD5.raw` itself cannot be published. NTFS volume shadow copies are decoded by the program itself and served the same way.

Identification walks from the outside inward, and each opened layer is identified again. LUKS, BitLocker, Linux RAID (including metadata 0.9 and 1.0, whose filesystem signature stays visible), IMSM, DDF, and LVM are taken before the filesystem inside them. A partition table found inside a decrypted volume, an assembled array, or a logical volume is mapped and walked the same way. LUKS is opened read-only with `cryptsetup`. BitLocker is opened read-only with `dislocker` when that program is installed. Each encrypted partition is unlocked on its own: `--key-file` may be repeated and each file is tried on every LUKS volume, `--passphrase` may be repeated when the passwords differ, and `--pass-list FILE` reads one password per line and tries each of them on every encrypted volume and on an encrypted archive. A password that opened one volume is tried on the next. Anything still closed asks for that volume's password, and an empty answer skips it. A 48-digit BitLocker value is tried both as a recovery password and as a user password. LVM physical volumes are left inactive unless `--lvm` is set (or the option is enabled in the menu). All of this image's physical volumes are attached before `vgchange --readonly --partial -ay`, so a volume group that spans several partitions still activates, and a missing physical volume does not reject the ones that are present. A volume group name that already exists on the host is refused. Linux RAID, IMSM, and DDF members are assembled with `mdadm --assemble --readonly --run` and served as `md0`, `md1`, and so on. A missing mirror is started degraded. `--force` is not used, because it rewrites superblocks, and an array UUID that is already active on the host is refused. `--no-raid` skips assembly. Members discovered inside LUKS or on a logical volume are assembled in a later pass. A Windows dynamic disk is assembled with `ldmtool` and served as `ldm0`, `ldm1`, and so on. `ldmtool` is pointed only at this image, and each volume is forced read-only; `--no-ldm` skips that. A mirror missing a disk can still be assembled. RAID-5 missing a disk cannot.

## Layout of a session

The directory itself is the only mount, and that process keeps running after the command returns. `MD5.raw`, `MD5_info.txt`, `MD5_info.json`, `MD5_p1`, and the files inside the volume directories are entries in that one filesystem. One `MD5.raw` is published for each image. Partitions are not read through that file. They are read-only device-mapper maps on a read-only NBD device, and the filesystem reader in this process reads those devices. A mount cannot stall the kernel the way a loop device on a FUSE file can. `dmsetup` comes from `device-mapper` on Arch and `dmsetup` on Debian. Bookkeeping lives in `/run/fallbackmounter/<id>` and is removed by `umount`. `fallbackmounter umount` stops the FUSE process, removes the maps and the decoder, and leaves the directory empty.

`MD5_info.txt` and `MD5_info.json` describe that image, the volumes that were mounted, and the EWF header metadata (case number, examiner, description, notes, acquisition software and dates, source and subject rows, sector and chunk sizes, and the metadata MD5). One pair is published for each image. They exist only while the image is mounted. `probe` prints the structure it assumes: partition start and size, the detected content, and the detail it can read without mounting. A partition whose type is not recognized is searched through its first 4 MiB for the start of a filesystem, LVM physical volume, LUKS header, or other volume. A disk image with no partition table is searched the same way, and for an MBR, GPT, or BSD label in that window. The mount then uses the offset where the volume actually begins. `probe -j` prints that structure as JSON. A BitLocker volume is checked for a clear key and for a TPM protector. A user password is written as `$bitlocker$1$` and `$bitlocker$0$`, each on its own line with nothing in front of it. Those lines are repeated under a `passwords:` heading. The text interface can save just that list. A TPM protector and a recovery password have no such line. LUKS1 reports its cipher and active keyslots. The LUKS keyslot material is not copied into the probe. The probe does include a LUKS version, cipher, and UUID, a BitLocker signature, RAID level, UUID, and member count, LVM volume-group and logical-volume names, btrfs labels and subvolume names stored in the root tree, and an NTFS volume-shadow-copy header. RAID members are assembled read-only when the image is mounted. `--no-raid` leaves them unassembled. LVM logical volumes are activated read-only. `--no-lvm` leaves them inactive.

`-t` / `--type` mounts with a chosen type (`ext4`, `ntfs`, `luks`, `bitlocker`, `lvm`, `raid`, and the other filesystem names). `-o` / `--offset` mounts a byte range instead of the partition table. A plain integer is a byte offset. `0x100000` is hexadecimal. `b4` is block 4, and a block is 512 bytes. `p1` and `p2` use the start of detected partition 1 and partition 2. `1M`, `2048s`, and `1M:32M` are accepted. A range that starts on a detected partition is still called `pN`; any other range is `o1`, `o2`, and so on.

`export IMAGE... TARGETDIR` copies every readable volume into `TARGETDIR` and does not leave a mount behind. It also writes `TARGETDIR/MD5_info.txt` and `TARGETDIR/MD5_info.json` for each image, with the same description and EWF metadata as the mount. The directory names start with the MD5 stored in the EWF metadata. Partition 1 is `TARGETDIR/MD5_content_p1`, partition 2 is `MD5_content_p2`, and an NTFS shadow copy is `MD5_content_p1s1`. `MD5_meta_p1` and the rest repeat that tree. A volume assembled from more than one image uses `span` in place of the MD5. A directory stays a directory. A file or link of the same name contains JSON instead of the original bytes. That JSON has the path in the original filesystem, the type (`file`, `link`, `directory` is not given its own file), mode, permissions, owner, size, link count, inode, device id, block count, timestamps, and the filesystem fields the reader could see. A regular file and a symbolic link also have MD5 and SHA1 of their contents. Files larger than 1 GiB are still copied, with both hashes left empty, unless `--maxhashsize` sets another limit (`1M`, `1MiB`, `1G`, `1GiB`, or a byte count). The JSON keeps the original mode, owner, and timestamps. An archive or virtual disk found in a copied volume is opened beside that file. `compressed.zip` produces `compressed.zip.content`, or `compressed.zip.content1` when that directory already exists. Archives inside it are opened the same way, 16 levels deep unless `--depth` sets another limit. A virtual disk is analyzed with the same export as the source image. This work uses one thread per processor, leaving one core free when more than two are present, and never more than 32. `--jobs N` uses N threads instead. The files and directories under `content-` and `meta-` are owned by the user who started the program. That user can enter every directory, read and write the files, and remove the tree. No file is executable. Access and modification times are copied from the source. Carved files go into `TARGETDIR/content-carved`, and `TARGETDIR/meta-carved` repeats those names as JSON. That JSON has the file name, the byte size, the offset in the image, the length, how the end was chosen, the PRONOM identifier, the format name, the signature-file version, and MD5 and SHA1. The hash uses the same size limit as the other files. The directory is created if needed and must be empty. `export` takes the same options as `mount`, including `--passphrase` and `--pass-list`. The program is started as a normal user. Mount, export, and unmount run through sudo. A password is requested only when sudo requires one.

`carve DIRECTORY IMAGE` scans the image for PRONOM start signatures and writes each hit into `DIRECTORY`. When the signature has an end pattern of at least two bytes, the file is cut at the first match and the scan continues after that file. ZIP local headers are cut at the first end-of-central-directory record. A signature with no usable end is written only when the start pattern is at least six bytes, and then only up to 1 MiB. On a filesystem volume, headers are tested every 512 bytes from the start of that volume. Bytes outside a recognized volume are tested one by one. `DIRECTORY/manifest.tsv` lists the offset, length, and PRONOM name. The signature file is `share/pronom-binary-signature.xml`, published by The National Archives (UK) under the Open Government Licence v3.0. `FALLBACKMOUNTER_PRONOM` or `--signatures` selects another copy. Carving reads EWF/E01 images directly. On a terminal, one line on standard output is replaced in place with the percentage, the elapsed time, the estimated time remaining, how many files have been found, and a rotating mark. The estimate uses the bytes already read, so it appears as soon as the scan has moved. That line is updated once a second. The program also prints when carving starts, with the image size and the number of signatures. A problem is written to standard error and the rest of the work continues.

`fallbackmounter doctor` lists optional programs. It also lists kernel filesystem modules, which are not used to serve volume contents. A missing optional tool skips that one container and leaves the others available.
