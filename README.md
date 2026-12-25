```
 _____     _ _ _           _   _____             _
|   __|___| | | |_ ___ ___| |_|     |___ _ _ ___| |_ ___ ___
|   __| .'| | | . | .'|  _| '_| | | | . | | |   |  _| -_|  _|
|__|  |__,|_|_|___|__,|___|_,_|_|_|_|___|___|_|_|_| |___|_|
```

Read-only mounter for raw disks, live block devices, and forensic images. The program is free software under the GNU General Public License, version 2 or later. The PRONOM signature file is not part of that grant; it stays under the Open Government Licence, as described in `LICENSE`.
`fallbackmounter mount image` mounts every mountable partition on its own mount point under `/run/media`. The image name is the file name without the EWF suffix:

```
/run/media/diskp1     partition 1 of disk.E01
/run/media/diskp2     partition 2 of disk.E01
```

`fallbackmounter mount image target_dir` mounts every mountable partition as `target_dir/<image-name>p1`, `target_dir/<image-name>p2`, and so on. The last argument is the target directory when it is an empty directory. `target_dir` and missing parent directories are created if needed.

`fallbackmounter mount -m image1 image2 image3` mounts several images as one session. `fallbackmounter mount --multi image1 image2 target_dir` does the same when the last argument is an empty directory. Linux RAID members and LVM physical volumes are found on every image and rebuilt together.

`fallbackmounter mount -p p1,ntfs image` mounts the first partition in the partition table as NTFS. `fallbackmounter mount -p p1,auto image` mounts only the first partition and detects its type. `--part` is the same option as `-p`. `fallbackmounter mount -p 2048,fat32 image` mounts the bytes at offset 2048 as FAT32, which is `vfat`. The offset may be decimal bytes, hexadecimal such as `0x800`, or a 512-byte block such as `b20`. `-p` may be repeated. On `--multi`, `i1p1` is partition 1 of the first image and `i2p1` is partition 1 of the second image: `fallbackmounter mount --multi --part i1p1,fat32 --part i2p1,ntfs image1 image2`.

Partition numbers follow the partition table, in the same way `/dev/sda1` is partition 1. A filesystem image with no partition table is mounted at `p1`. Swap, extended containers, and unrecognized regions are reported and left unmounted.

An NTFS filesystem that contains volume shadow copies is shown as it is now, and each copy is rebuilt beside it. `p1s1` is the oldest copy on `p1`, then `p1s2`, and so on. The copy is the volume as it was at that time: current data, with the copy-on-write blocks from that snapshot and every newer snapshot put back. Each copy is read through the same mount.

The image is never opened for writing. Loop devices and device-mapper maps are created read-only, and `blkid` is run with `-p -c /dev/null` so it does not consult a cache. There is no xmount-style write overlay. File and directory contents are read in this process. Kernel filesystem modules are not used for those volumes. Each partition is bind-mounted on its own path. `umount` removes those mounts.

## Build

The program links libfuse 3 and zlib, and libzstd when that library is present at compile time. Mounting also needs `dmsetup`, `mount`, `losetup`, and `blkid` from util-linux, `modprobe` from kmod, and `sudo` when the program is not started as root. EWF is decoded by the program itself. The result is a single binary, `fallbackmounter`. Filesystem contents are read by the program. Kernel filesystem modules, libext2fs, libntfs-3g, and apfs-fuse are not used.

On Arch, Debian, Ubuntu, Fedora, openSUSE, or Alpine, this installs those libraries and the packaged external programs, then compiles:

```sh
./make-bin.sh --deps
```

`./make-bin.sh --deb` does the same compile and writes `dist/fallbackmounter_<version>_<arch>.deb`. Install that package with `sudo apt install ./dist/fallbackmounter_*.deb`. The Arch package is `packaging/arch/PKGBUILD`.

Arch Linux, by package name:

```sh
sudo pacman -S base-devel pkgconf fuse3 zlib device-mapper util-linux kmod libarchive bzip2 xz zstd lz4 qemu-img cryptsetup lvm2 mdadm libldm
make
sudo make install
```

On Arch, `dislocker` and `afflib` are installed by `./make-bin.sh --deps` when the repository that carries them is enabled. The Arch package lists both as optional. `7zip` and `unrar` are in the official repositories and are optional packages as well; `--deps` installs them. `pigz`, `lbzip2`, `pbzip2`, and `unzip` are optional accelerators or fallbacks. Debian, Ubuntu, and Fedora ship `dislocker` and `affuse` in the official repositories, and the Debian package depends on them. The Debian package recommends `7zip` (on Debian 12 and Ubuntu 22.04 that recommendation is also satisfied by `p7zip-full`).

Debian stable and Ubuntu, by package name:

```sh
sudo apt install build-essential pkgconf libfuse3-dev zlib1g-dev libzstd-dev fuse3 dmsetup util-linux kmod libarchive-tools bzip2 xz-utils zstd lz4 qemu-utils cryptsetup lvm2 mdadm ldmtool dislocker afflib-tools
make
sudo make install
```

Fedora, by package name:

```sh
sudo dnf install gcc make pkgconf-pkg-config fuse3-devel zlib-devel libzstd-devel fuse3 device-mapper util-linux kmod bsdtar bzip2 xz zstd lz4 qemu-img cryptsetup lvm2 mdadm libldm dislocker afftools
make
sudo make install
```

| Program | What it is for | Arch | Debian and Ubuntu | Fedora | openSUSE |
| --- | --- | --- | --- | --- | --- |
| libfuse 3 | the mount | `fuse3` | `libfuse3-dev` | `fuse3-devel` | `fuse3-devel` |
| zlib | compressed images and SquashFS | `zlib` | `zlib1g-dev` | `zlib-devel` | `zlib-devel` |
| libzstd | btrfs zstd extents | `zstd` | `libzstd-dev` | `libzstd-devel` | `libzstd-devel` |
| `dmsetup` | read-only partition maps | `device-mapper` | `dmsetup` | `device-mapper` | `device-mapper` |
| `mount`, `losetup`, `blkid`, `umount` | bind mounts, BitLocker loop devices, and volume labels | `util-linux` | `util-linux` | `util-linux` | `util-linux` |
| `modprobe` | load the nbd kernel module | `kmod` | `kmod` | `kmod` | `kmod` |
| `sudo` | mount, export, and umount when the program is not root | `sudo` | `sudo` | `sudo` | `sudo` |
| `qemu-nbd` | qcow, vmdk, vdi, vhd, vhdx, qed, Parallels, Bochs, dmg | `qemu-img` | `qemu-utils` | `qemu-img` | `qemu-tools` |
| `bsdtar` | zip, tar, rar, 7z, and encrypted zip | `libarchive` | `libarchive-tools` | `bsdtar` | `bsdtar` |
| `bzip2`, `xz`, `zstd`, `lz4` | compressed disk images | `bzip2`, `xz`, `zstd`, `lz4` | `bzip2`, `xz-utils`, `zstd`, `lz4` | the same names | the same names |
| `7z` | 7z and encrypted archives when `bsdtar` cannot open them | `7zip` | `7zip` or `p7zip-full` | `7zip` | `7zip` |
| `unrar` | encrypted rar when `bsdtar` cannot open it | `unrar` | `unrar`, non-free | when the distribution ships it | when the distribution ships it |
| `affuse` | AFF images | `afflib`, when that repository is enabled | `afflib-tools` | `afftools` | when the distribution ships it |
| `cryptsetup` | LUKS | `cryptsetup` | `cryptsetup` | `cryptsetup` | `cryptsetup` |
| `dislocker` | BitLocker | `dislocker`, when that repository is enabled | `dislocker` | `dislocker` | when the distribution ships it |
| `lvm` | LVM | `lvm2` | `lvm2` | `lvm2` | `lvm2` |
| `mdadm` | Linux RAID, IMSM, DDF | `mdadm` | `mdadm` | `mdadm` | `mdadm` |
| `ldmtool` | Windows dynamic disks | `libldm` | `ldmtool` | `libldm` | when the distribution ships it |
ext2, ext3, ext4, NTFS, APFS, XFS, F2FS, JFS, SquashFS, Minix, btrfs, ZFS, FAT, exFAT, and ISO 9660 are read inside this program and do not add a package. A missing optional program is reported when that image or volume is opened, and the other volumes stay available. `./scripts/check-deps.sh` and `fallbackmounter doctor` list what this machine has.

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

Arch AUR: `packaging/arch/PKGBUILD` is a `fallbackmounter-git` package (`makepkg -si` from that directory after the PKGBUILD is on the AUR). Its `depends` are the libraries and the external programs in the table above. When you want to publish: `./packaging/arch/push-aur.sh` (`--dry-run` prepares the files and does not push). Debian and Ubuntu: `./make-bin.sh --deb`, then `sudo apt install ./dist/fallbackmounter_*.deb`.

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
sudo fallbackmounter mount -t ext4 -o 1M:32M disk.E01 /mnt/case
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
| qcow, qcow2, vmdk, vdi, vhd, vhdx, qed, Parallels, Bochs, dmg | `qemu-nbd --read-only --cache=none` |
| ISO 9660 image | read as a raw disk |
| AFF | `affuse`, when it is installed |
| gzip, bzip2, xz, zstd, lz4 | decompressed, then opened as the image inside |
| zip, tar, rar, 7z | extracted. A disk image inside is opened. Otherwise the files are `p1` |
| Xen XVA | the chunk files are joined into a raw disk |

`qemu-nbd`, `affuse`, `bsdtar`, `7z`, and `unrar` come from the packages in the table under Build. gzip is decompressed by the program. bzip2, xz, zstd, and lz4 use those programs when they are installed. xz uses every core, or `--jobs` when that is set. A 7z archive is unpacked with 7z on several cores. pigz, lbzip2, or pbzip2 are used for gzip and bzip2 when one of them is installed. An archive that holds a disk image is opened as that image. An archive of ordinary files is one volume, `p1`, and `raw` is the archive itself. A disk image stored beside other files is the image that is opened. `--passphrase` and `--pass-list FILE` are tried on an encrypted archive as well as on LUKS and BitLocker. A password is requested only when none of those opens it.

## Filesystems

Every served filesystem is read by this program, read-only. Kernel filesystem drivers are not used. The readers follow the public on-disk layouts used by forensic tools such as The Sleuth Kit and libyal: they do not replay a journal, they do not write, and a damaged inode, directory entry, or extent is skipped so the rest of the volume stays readable. `ext2`, `ext3`, and `ext4` read extents and classic block maps. NTFS reads a dirty volume without replaying `$LogFile`, and system files such as `$MFT` stay visible. FAT12, FAT16, FAT32, exFAT, and ISO 9660 (including Joliet) are read by the program itself. ZFS is read by the program itself from a single leaf vdev: compression off, empty, or lz4, and legacy znodes with microzap directories. Each dataset is published as `p1`, `p1v1`, `p1v2`, and so on. `--zfs-dataset NAME` opens one dataset. A file that uses system attributes is skipped rather than shown with the wrong contents. This reader was checked against a pool image built for it. It was not checked against a pool created by OpenZFS. APFS reads every unencrypted volume in the container. The first is `p1`, and later volumes are `p1v1`, `p1v2`, and so on. `--apfs-volume NAME` opens one volume. The FUSE mount is `ro,nosuid,nodev,noexec`.

XFS, F2FS, JFS, SquashFS, and Minix are read by the program. XFS reads short directories and extent files, including large extent counts and bigtime stamps. F2FS reads inline files and directories and direct block addresses. JFS reads a directory stored in the inode and a file extent stored in the inode; a name is taken from its low byte. SquashFS reads a gzip image, including a fragment tail. Minix reads versions 2 and 3. `hfsplus`, `udf`, `nilfs2`, `reiserfs`, `ufs`, and ReFS are identified and not served. btrfs is read from its default subvolume, and each other subvolume is published as `p1v1`, `p1v2`, and so on. `--btrfs-subvol NAME` opens one subvolume. Storage Spaces pools are named and left unassembled. If the first sector of an NTFS, FAT32, or exFAT volume is not a boot sector and the backup is intact, a read-only view uses that backup as sector 0 and the image is left unchanged. One volume that cannot be read is recorded in `<image-name>_info.txt` and on standard output; the command fails only when `MD5.raw` itself cannot be published. NTFS volume shadow copies are decoded by the program itself and served the same way.

Identification walks from the outside inward, and each opened layer is identified again. LUKS, BitLocker, Linux RAID (including metadata 0.9 and 1.0, whose filesystem signature stays visible), IMSM, DDF, and LVM are taken before the filesystem inside them. A partition table found inside a decrypted volume, an assembled array, or a logical volume is mapped and walked the same way. LUKS is opened read-only with `cryptsetup`. BitLocker is opened read-only with `dislocker` when that program is installed. Each encrypted partition is unlocked on its own: `--key-file` may be repeated and each file is tried on every LUKS volume, `--passphrase` may be repeated when the passwords differ, and `--pass-list FILE` reads one password per line and tries each of them on every encrypted volume and on an encrypted archive. A password that opened one volume is tried on the next. Anything still closed asks for that volume's password, and an empty answer skips it. A 48-digit BitLocker value is tried both as a recovery password and as a user password. LVM physical volumes are activated read-only. All of this image's physical volumes are attached before `vgchange --readonly --partial -ay`, so a volume group that spans several partitions still activates, and a missing physical volume does not reject the ones that are present. A volume group name that already exists on the host is refused. Linux RAID, IMSM, and DDF members are assembled with `mdadm --assemble --readonly --run` and served as `md0`, `md1`, and so on. If that assemble fails, the array is reconstructed read-only from the member bytes, including RAID-5 and RAID-6 with a missing disk. `--raid-level`, `--raid-order`, `--chunk`, `--parity-layout`, and `--missing-member` set the geometry when the superblock is damaged. `--force` is not used, because it rewrites superblocks, and an array UUID that is already active on the host is refused. Members discovered inside LUKS or on a logical volume are assembled in a later pass. A Windows dynamic disk is assembled with `ldmtool` and served as `ldm0`, `ldm1`, and so on. `ldmtool` is pointed only at this image, and each volume is forced read-only. A mirror missing a disk can still be assembled.

## Layout of a session

Each volume is its own mount, and that process keeps running after the command returns. Without a target directory the mounts are `/run/media/<image-name>p1`, `/run/media/<image-name>p2`, and so on. With a target directory they are `target_dir/<image-name>p1`, `target_dir/<image-name>p2`, and so on. Partitions are read-only device-mapper maps on a read-only NBD device, and the filesystem reader in this process reads those devices. A mount cannot stall the kernel the way a loop device on a FUSE file can. `dmsetup` comes from `device-mapper` on Arch and `dmsetup` on Debian. Bookkeeping lives in `/run/fallbackmounter/<id>` and is removed by `umount`. `fallbackmounter umount` stops the FUSE process, removes the maps and the decoder, and removes the volume mounts.

`<image-name>_info.txt` and `<image-name>_info.json` describe that mounted image, the volumes that were mounted, and the EWF header metadata (case number, examiner, description, notes, acquisition software and dates, source and subject rows, sector and chunk sizes, and the metadata MD5). One pair is published for each image. They exist only while the image is mounted. `probe` prints the structure it assumes: partition start and size, the detected content, and the detail it can read without mounting. A partition whose type is not recognized is searched through its first 4 MiB for the start of a filesystem, LVM physical volume, LUKS header, or other volume. A disk image with no partition table is searched the same way, and for an MBR, GPT, GPT backup, or BSD label. The rest of the source is then scanned for lost volumes. `--scan-step BYTES` sets that scan step. The mount then uses the offset where the volume actually begins. `probe -j` prints that structure as JSON. A BitLocker volume is checked for a clear key and for a TPM protector. A user password is written as `$bitlocker$1$` and `$bitlocker$0$`, each on its own line with nothing in front of it. Those lines are repeated under a `passwords:` heading. The text interface can save just that list. A TPM protector and a recovery password have no such line. LUKS1 reports its cipher and active keyslots. The LUKS keyslot material is not copied into the probe. The probe does include a LUKS version, cipher, and UUID, a BitLocker signature, RAID level, UUID, and member count, LVM volume-group and logical-volume names, btrfs labels and subvolume names stored in the root tree, and an NTFS volume-shadow-copy header. RAID members are assembled read-only when the image is mounted. LVM logical volumes are activated read-only.

`-p PART,TYPE` and `--part PART,TYPE` mount one partition or offset as that type. `p1` is the first partition in the partition table. `auto` detects the type. On `--multi`, `i1p1` is partition 1 of the first image. A plain integer is a byte offset, `0x800` is hexadecimal, and `b20` is block 20. `fat32` is `vfat`. `-t` / `--type` mounts with a chosen type (`ext4`, `ntfs`, `luks`, `bitlocker`, `lvm`, `raid`, and the other filesystem names). `-o` / `--offset` mounts a byte range instead of the partition table. A plain integer is a byte offset. `0x100000` is hexadecimal. `b4` is block 4, and a block is 512 bytes. `p1` and `p2` use the start of detected partition 1 and partition 2. `1M`, `2048s`, and `1M:32M` are accepted. A range that starts on a detected partition is still called `pN`; any other range is `o1`, `o2`, and so on.

`export IMAGE... TARGETDIR` copies every readable volume into `TARGETDIR`, including NTFS shadow copies that hold older versions of the files, and does not leave a mount behind. It also writes `TARGETDIR/MD5_info.txt` and `TARGETDIR/MD5_info.json` for each image, with the same description and EWF metadata as the mount. The directory names start with the MD5 stored in the EWF metadata. Partition 1 is `TARGETDIR/MD5_content_p1`, partition 2 is `MD5_content_p2`, and an NTFS shadow copy is `MD5_content_p1s1`. `MD5_meta_p1` and the rest repeat that tree. A volume assembled from more than one image uses `span` in place of the MD5. A directory stays a directory. A file or link of the same name contains JSON instead of the original bytes. That JSON has the path in the original filesystem, the type (`file`, `link`, `directory` is not given its own file), mode, permissions, owner, size, link count, inode, device id, block count, timestamps, and the filesystem fields the reader could see. A regular file and a symbolic link also have MD5 and SHA1 of their contents. Files larger than 1 GiB are still copied, with both hashes left empty, unless `--maxhashsize` sets another limit (`1M`, `1MiB`, `1G`, `1GiB`, or a byte count). The JSON keeps the original mode, owner, and timestamps. An archive or virtual disk found in a copied volume is opened beside that file. `compressed.zip` produces `compressed.zip.content`, or `compressed.zip.content1` when that directory already exists. Archives inside it are opened the same way, 16 levels deep unless `--depth` sets another limit. A virtual disk is analyzed with the same export as the source image. This work uses one thread per processor, leaving one core free when more than two are present, and never more than 32. `--jobs N` uses N threads instead. The files and directories under `content-` and `meta-` are owned by the user who started the program. That user can enter every directory, read and write the files, and remove the tree. No file is executable. Access and modification times are copied from the source. By default, export also carves the whole image into `TARGETDIR/MD5_content_carved`, each partition and shadow copy into `TARGETDIR/MD5_content_p1_carved` and the matching names, and each unknown container file into a `.carved` directory beside that file. `MD5_meta_carved` and the other meta directories repeat those names as JSON. That JSON has the file name, the byte size, the offset in the image, the length, how the end was chosen, the PRONOM identifier, the format name, the signature-file version, and MD5 and SHA1. The hash uses the same size limit as the other files. `--no-carving` copies the files and skips carving. `--carving-only` carves and skips the filesystem copy. Carving scans for PRONOM start signatures. When the signature has an end pattern of at least two bytes, the file is cut at the first match and the scan continues after that file. ZIP local headers are cut at the first end-of-central-directory record. A signature with no usable end is written only when the start pattern is at least six bytes, and then only up to 1 MiB. On a filesystem volume, headers are tested every 512 bytes from the start of that volume. Bytes outside a recognized volume are tested one by one. The signature file is `share/pronom-binary-signature.xml`, published by The National Archives (UK) under the Open Government Licence v3.0. `FALLBACKMOUNTER_PRONOM` or `--signatures` selects another copy. On a terminal, one line on standard output is replaced in place with the percentage, the elapsed time, the estimated time remaining, how many files have been found, and a rotating mark. The directory is created if needed and must be empty. `mount` and `export` take `--passphrase` and `--pass-list`. The program is started as a normal user. Mount, export, and unmount run through sudo. A password is requested only when sudo requires one.

`fallbackmounter doctor` lists optional programs and the in-tree filesystem readers. A missing optional tool skips that one container and leaves the others available.
