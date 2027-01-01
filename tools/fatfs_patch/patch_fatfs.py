#!/usr/bin/env python3
"""
Generates components/fatfs: ESP-IDF's FAT component with exFAT switched on, so
SDXC cards work as sold. ESP-IDF hard-codes FF_FS_EXFAT to 0 with no Kconfig
option; the rest of its FAT layer already supports exFAT.

The framework package is never modified. ESP-IDF picks a project component over
the framework one of the same name.

Run directly (python3 tools/fatfs_patch/patch_fatfs.py [IDF_PATH]) or from
PlatformIO as an extra script. Re-generates only when the framework or this
script changes.
"""
import hashlib
import os
import shutil
import sys

OLD = "#define FF_FS_EXFAT\t\t0\n"
NEW = "#define FF_FS_EXFAT\t\t1\t/* Tape Deck patch (tools/fatfs_patch): was 0 */\n"
# A folder opened from where a listing found it, and not by its path: f_opendir() looks for every name of a path in its folder from that folder's
# beginning, so going through a library of 1,700 artists read the whole list of artists again for every artist and album. FAT and exFAT.
# What a listing said stops being true when names come into its folder or leave it. So every folder that happens to is marked with a number that
# only grows (in FF_SPOT_DIRS places, by where the folder begins: two folders may share one, which errs on the safe side), and what was listed
# before that is refused with FR_INVALID_OBJECT, as is going on with the listing itself.
H_AT = "FRESULT f_readdir (FF_DIR* dp, FILINFO* fno);"
H_NEW = """
/* Tape Deck patch (tools/fatfs_patch): handles. A handle (FF_SPOT) says where on the card a file or folder is, so it can be opened without its
   path being looked for again, name by name, each from the beginning of its folder:
     f_spot()          a path's handle
     f_readdir_spot()  f_readdir() that also gives each item's handle
     f_opendir_spot()  opens the folder a handle is of, to list it
     f_open_spot()     opens the file a handle is of, to read it
   A handle holds until a name comes into the folder it was found in, or leaves it (made, removed, renamed, by anyone). After that the calls that
   take it give FR_INVALID_OBJECT, and so does f_readdir_spot() for a listing that was under way: get it again, list again from the beginning.
   drive: "0:", or "" for the default one. Through ESP-IDF's file functions (fopen, open) a file's handle opens as the path ff_spot_path() makes
   of it, to read only; a handle that holds no more fails there with EBADF. */
typedef struct { DWORD sclust, c_scl, c_size, c_ofs, stamp; FSIZE_t objsize; WORD id; BYTE stat, attr, root; } FF_SPOT;
FRESULT f_spot (const TCHAR* path, FF_SPOT* spot);
FRESULT f_readdir_spot (FF_DIR* dp, FILINFO* fno, FF_SPOT* spot);
FRESULT f_opendir_spot (FF_DIR* dp, const TCHAR* drive, const FF_SPOT* spot);
FRESULT f_open_spot (FIL* fp, const TCHAR* drive, const FF_SPOT* spot);
/* mount: where the card is, "/sdcard". ext: how the name ends, ".mp3", for whoever tells a file's kind by that; or "" */
#define FF_SPOT_PATH "/:spot:"		/* no file can be called that: a name has no colon */
void ff_spot_path (char* buf, unsigned cap, const char* mount, const FF_SPOT* spot, const char* ext);
int ff_spot_from_path (const char* path, FF_SPOT* spot);	/* 1: it was such a path */
"""
H_FS = "\tWORD\tid;\t\t\t/* Volume mount ID */\n"
H_FS_NEW = "#define FF_SPOT_DIRS 256\n\tDWORD\tchanges;\t/* Tape Deck patch: how often names came or went, and when last in which folder */\n\tDWORD\tchanged[FF_SPOT_DIRS];\n"
H_DIR = "\tDWORD\tdptr;\t\t/* Current read/write offset */\n"
H_DIR_NEW = "\tDWORD\tlisted;\t\t/* Tape Deck patch: FATFS.changes when f_readdir_spot() began this listing */\n"
C_MARK = "\tfs->changed[dp->obj.sclust % FF_SPOT_DIRS] = ++fs->changes;\t/* Tape Deck patch: see f_readdir_spot() */\n"
C_IN = ["\tFF_DIR* dp\t\t\t\t\t\t/* Target directory with object name to be created */\n)\n{\n\tFRESULT res;\n\tFATFS *fs = dp->obj.fs;\n",
        "\tFF_DIR* dp\t\t\t\t\t/* Directory object pointing the entry to be removed */\n)\n{\n\tFRESULT res;\n\tFATFS *fs = dp->obj.fs;\n"]
V_AT = "    FRESULT res = f_open(&fat_ctx->files[fd], path, fat_mode_conv(flags));\n"
V_NEW = """    FRESULT res;
    FF_SPOT spot;                                           /* Tape Deck patch: a file's handle as a path, see ff.h */
    if (ff_spot_from_path(path, &spot)) res = (flags & O_ACCMODE) == O_RDONLY ? f_open_spot(&fat_ctx->files[fd], fat_ctx->fat_drive, &spot) : FR_DENIED;
    else res = f_open(&fat_ctx->files[fd], path, fat_mode_conv(flags));
"""
C_NEW = r"""

/*-----------------------------------------------------------------------*/
/* Tape Deck patch (tools/fatfs_patch): handles. See ff.h                */
/*-----------------------------------------------------------------------*/

/* dp: at an item that was just found or read, its entry loaded */
static void spot_of (FATFS* fs, FF_DIR* dp, FF_SPOT* spot, BYTE attr, DWORD stamp)
{
	memset(spot, 0, sizeof *spot);
	spot->attr = attr;
	spot->id = fs->id;
	spot->stamp = stamp;
	spot->c_scl = dp->obj.sclust;
#if FF_FS_EXFAT
	if (fs->fs_type == FS_EXFAT) {
		spot->c_size = ((DWORD)dp->obj.objsize & 0xFFFFFF00) | dp->obj.stat;
		spot->c_ofs = dp->blk_ofs;
		spot->sclust = ld_32(fs->dirbuf + XDIR_FstClus);
		spot->objsize = ld_64(fs->dirbuf + XDIR_FileSize);
		spot->stat = fs->dirbuf[XDIR_GenFlags] & 2;
	} else
#endif
	{
		spot->c_ofs = dp->dptr;				/* its short entry */
		spot->sclust = ld_clust(fs, dp->dir);
	}
}

static int spot_holds (FATFS* fs, const FF_SPOT* spot)
{
	return spot->id == fs->id && (spot->root || fs->changed[spot->c_scl % FF_SPOT_DIRS] <= spot->stamp);
}

FRESULT f_spot (
	const TCHAR* path,	/* Pointer to the file or directory path */
	FF_SPOT* spot		/* Its handle */
)
{
	FRESULT res;
	FF_DIR dj;
	DEF_NAMEBUFF


	if (!spot) return FR_INVALID_PARAMETER;
	res = mount_volume(&path, &dj.obj.fs, 0);
	if (res == FR_OK) {
		FATFS *fs = dj.obj.fs;
		DWORD stamp = fs->changes;
		INIT_NAMEBUFF(fs);
		res = follow_path(&dj, path);
		if (res == FR_OK) {
			if (dj.fn[NSFLAG] & NS_NONAME) {	/* The card itself */
				memset(spot, 0, sizeof *spot);
				spot->attr = AM_DIR; spot->id = fs->id; spot->root = 1;
			} else {
				spot_of(fs, &dj, spot, dj.obj.attr, stamp);
			}
		}
		FREE_NAMEBUFF();
	}
	LEAVE_FF(dj.obj.fs, res);
}

FRESULT f_readdir_spot (
	FF_DIR* dp,			/* Pointer to the open directory object */
	FILINFO* fno,		/* Pointer to file information to return */
	FF_SPOT* spot		/* The item's handle */
)
{
	FRESULT res;
	FATFS *fs;
	DEF_NAMEBUFF


	if (!fno || !spot) return FR_INVALID_PARAMETER;
	res = validate(&dp->obj, &fs);	/* Check validity of the directory object */
	if (res == FR_OK) {
		fno->fname[0] = 0;
		memset(spot, 0, sizeof *spot);
		if (dp->dptr == 0) dp->listed = fs->changes;		/* The listing begins */
		if (fs->changed[dp->obj.sclust % FF_SPOT_DIRS] > dp->listed) LEAVE_FF(fs, FR_INVALID_OBJECT);
		INIT_NAMEBUFF(fs);
		res = DIR_READ_FILE(dp);		/* Read an item */
		if (res == FR_NO_FILE) res = FR_OK;
		if (res == FR_OK) {
			get_fileinfo(dp, fno);
			if (fno->fname[0]) spot_of(fs, dp, spot, fno->fattrib, dp->listed);
			res = dir_next(dp, 0);
			if (res == FR_NO_FILE) res = FR_OK;
		}
		FREE_NAMEBUFF();
	}
	if (fno && res != FR_OK) fno->fname[0] = 0;
	LEAVE_FF(fs, res);
}

FRESULT f_opendir_spot (
	FF_DIR* dp,			/* Pointer to directory object to create */
	const TCHAR* drive,	/* The drive: a path that needs no more than that */
	const FF_SPOT* spot	/* The folder's handle */
)
{
	FRESULT res;
	FATFS *fs;


	if (!dp || !spot) return FR_INVALID_OBJECT;
	res = mount_volume(&drive, &fs, 0);
	if (res == FR_OK) {
		memset(dp, 0, sizeof *dp);
		dp->obj.fs = fs;
		if (!spot_holds(fs, spot)) res = FR_INVALID_OBJECT;	/* No more what was found */
		else if (!(spot->attr & AM_DIR) || (!spot->root && spot->sclust < 2)) res = FR_NO_PATH;
		if (res == FR_OK) {
			dp->obj.sclust = spot->root ? 0 : spot->sclust;
#if FF_FS_EXFAT
			if (fs->fs_type == FS_EXFAT && !spot->root) {
				dp->obj.c_scl = spot->c_scl; dp->obj.c_size = spot->c_size; dp->obj.c_ofs = spot->c_ofs;
				dp->obj.objsize = spot->objsize; dp->obj.stat = spot->stat; dp->obj.n_frag = 0;
			}
#endif
			dp->obj.attr = AM_DIR;
			dp->obj.id = fs->id;
			res = dir_sdi(dp, 0);		/* Rewind directory */
#if FF_FS_LOCK
			if (res == FR_OK && dp->obj.sclust) {
				dp->obj.lockid = inc_share(dp, 0);
				if (!dp->obj.lockid) res = FR_TOO_MANY_OPEN_FILES;
			}
#endif
		}
	}
	if (res != FR_OK) dp->obj.fs = 0;

	LEAVE_FF(fs, res);
}

FRESULT f_open_spot (
	FIL* fp,			/* Pointer to the blank file object */
	const TCHAR* drive,	/* The drive: a path that needs no more than that */
	const FF_SPOT* spot	/* The file's handle */
)
{
	FRESULT res;
	FF_DIR dj;
	FATFS *fs;
	DEF_NAMEBUFF


	if (!fp || !spot) return FR_INVALID_OBJECT;
	res = mount_volume(&drive, &fs, FA_READ);
	if (res == FR_OK) {
		fp->obj.fs = fs;
		if (!spot_holds(fs, spot) || spot->root) res = FR_INVALID_OBJECT;
		else if (spot->attr & AM_DIR) res = FR_NO_FILE;
		if (res == FR_OK) {
			INIT_NAMEBUFF(fs);
			memset(&dj, 0, sizeof dj);		/* The folder it is in, at its entry: as if its name had just been found there */
			dj.obj.fs = fs;
			dj.obj.sclust = spot->c_scl;
#if FF_FS_EXFAT
			if (fs->fs_type == FS_EXFAT) { dj.obj.stat = (BYTE)spot->c_size; dj.obj.objsize = spot->c_size & 0xFFFFFF00; }
#endif
			res = dir_sdi(&dj, spot->c_ofs);
			if (res == FR_OK) res = DIR_READ_FILE(&dj);
			if (res == FR_NO_FILE || res == FR_INT_ERR) res = FR_INVALID_OBJECT;
			if (res == FR_OK && ((dj.obj.attr & AM_DIR) || (fs->fs_type == FS_EXFAT ? dj.blk_ofs : dj.dptr) != spot->c_ofs)) res = FR_INVALID_OBJECT;
#if FF_FS_LOCK
			if (res == FR_OK) res = chk_share(&dj, 0);
#endif
			if (res == FR_OK) {
				fp->dir_sect = fs->winsect;
				fp->dir_ptr = dj.dir;
#if FF_FS_LOCK
				fp->obj.lockid = inc_share(&dj, 0);
				if (fp->obj.lockid == 0) res = FR_INT_ERR;
#endif
			}
			if (res == FR_OK) {
#if FF_FS_EXFAT
				if (fs->fs_type == FS_EXFAT) {
					init_alloc_info(&fp->obj, &dj);
				} else
#endif
				{
					fp->obj.sclust = ld_clust(fs, dj.dir);
					fp->obj.objsize = ld_32(dj.dir + DIR_FileSize);
				}
#if FF_USE_FASTSEEK
				fp->cltbl = 0;
#endif
				fp->obj.id = fs->id;
				fp->flag = FA_READ;
				fp->err = 0;
				fp->sect = 0;
				fp->fptr = 0;
#if !FF_FS_READONLY && !FF_FS_TINY
#if FF_USE_DYN_BUFFER
				if (!fp->buf) {
					fp->buf = ff_memalloc(SS(fs));
					if (!fp->buf) res = FR_NOT_ENOUGH_CORE;
				}
				if (fp->buf)
#endif
				memset(fp->buf, 0, SS(fs));
#endif
#if FF_FS_LOCK
				if (res != FR_OK) dec_share(fp->obj.lockid);
#endif
			}
			FREE_NAMEBUFF();
		}
	}
	if (res != FR_OK) fp->obj.fs = 0;

	LEAVE_FF(fs, res);
}

void ff_spot_path (char* buf, unsigned cap, const char* mount, const FF_SPOT* spot, const char* ext)
{
	static const char hex[] = "0123456789abcdef";
	unsigned n = 0, i;
	const BYTE *b = (const BYTE *)spot;

	if (!cap) return;
	for (; *mount && n + 1 < cap; mount++) buf[n++] = *mount;
	for (i = 0; FF_SPOT_PATH[i] && n + 1 < cap; i++) buf[n++] = FF_SPOT_PATH[i];
	for (i = 0; i < sizeof *spot && n + 2 < cap; i++) { buf[n++] = hex[b[i] >> 4]; buf[n++] = hex[b[i] & 15]; }
	for (; ext && *ext && n + 1 < cap; ext++) buf[n++] = *ext;
	buf[n] = 0;
}

int ff_spot_from_path (const char* path, FF_SPOT* spot)
{
	const char *p = strstr(path, FF_SPOT_PATH);
	BYTE *b = (BYTE *)spot;
	unsigned i;

	if (!p) return 0;
	p += sizeof FF_SPOT_PATH - 1;
	for (i = 0; i < 2 * sizeof *spot; i++) {
		char c = p[i];
		BYTE v = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : 16;
		if (v > 15) return 0;
		b[i / 2] = (BYTE)(i & 1 ? b[i / 2] | v : v << 4);
	}
	return 1;
}
"""

SKIP = shutil.ignore_patterns("test_apps", "host_test", "test_*", "__pycache__")


# ESP-IDF tells only eMMC chips which sectors are free again: it asks sdmmc_can_trim(), which no SD card passes, though the next function knows the
# SD cards' way (discard). Not the plain erase for cards without it: they may take long over it, each time a file is removed.
D_AT = "            if (sdmmc_can_trim(card) != ESP_OK) {\n"
D_NEW = "            if (sdmmc_can_trim(card) != ESP_OK && (card->is_mmc || sdmmc_can_discard(card) != ESP_OK)) {\t/* Tape Deck patch: SD cards, too */\n"


def fingerprint(src, script):
    h = hashlib.sha256()
    for base, dirs, files in os.walk(src):
        dirs[:] = sorted(d for d in dirs if not d.startswith("test") and d not in ("host_test", "__pycache__"))
        for name in sorted(files):
            with open(os.path.join(base, name), "rb") as f:
                h.update(os.path.relpath(f.name, src).encode() + f.read())
    with open(script, "rb") as f:
        h.update(f.read())
    return h.hexdigest()


def generate(idf_path, project_dir, script):
    src = os.path.join(idf_path, "components", "fatfs")
    dst = os.path.join(project_dir, "components", "fatfs")
    stamp = os.path.join(dst, ".tapedeck-patch")
    fp = fingerprint(src, script)
    if os.path.exists(stamp):
        with open(stamp) as f:
            if f.read().strip() == fp:
                return
    conf = os.path.join("src", "ffconf.h")
    with open(os.path.join(src, conf), encoding="utf-8") as f:
        text = f.read()
    if text.count(OLD) != 1:
        raise SystemExit("fatfs patch: FF_FS_EXFAT line not found in " + os.path.join(src, conf))
    if os.path.lexists(dst):
        shutil.rmtree(dst)
    shutil.copytree(src, dst, ignore=SKIP)
    with open(os.path.join(dst, conf), "w", encoding="utf-8") as f:
        f.write(text.replace(OLD, NEW))
    head = os.path.join(dst, "src", "ff.h")
    with open(head, encoding="utf-8") as f:
        text = f.read()
    for at, new in ((H_AT, H_NEW), (H_FS, H_FS_NEW), (H_DIR, H_DIR_NEW)):
        if text.count(at) != 1:
            raise SystemExit("fatfs patch: not found in " + head + ": " + at.strip())
        text = text.replace(at, at + new)
    with open(head, "w", encoding="utf-8") as f:
        f.write(text)
    code = os.path.join(dst, "src", "ff.c")
    with open(code, encoding="utf-8") as f:
        text = f.read()
    for at in C_IN:
        if text.count(at) != 1:
            raise SystemExit("fatfs patch: not found in " + code + ": " + at.split("\n")[0].strip())
        text = text.replace(at, at + C_MARK)
    with open(code, "w", encoding="utf-8") as f:
        f.write(text + C_NEW)
    vfs = os.path.join(dst, "vfs", "vfs_fat.c")
    with open(vfs, encoding="utf-8") as f:
        text = f.read()
    if text.count(V_AT) != 1:
        raise SystemExit("fatfs patch: f_open's line not found in " + vfs)
    with open(vfs, "w", encoding="utf-8") as f:
        f.write(text.replace(V_AT, V_NEW))
    card = os.path.join(dst, "diskio", "diskio_sdmmc.c")
    with open(card, encoding="utf-8") as f:
        text = f.read()
    if text.count(D_AT) != 1:
        raise SystemExit("fatfs patch: the trim's condition not found in " + card)
    with open(card, "w", encoding="utf-8") as f:
        f.write(text.replace(D_AT, D_NEW))
    with open(stamp, "w") as f:
        f.write(fp + "\n")
    print("Tape Deck: generated components/fatfs (exFAT enabled, folders opened where a listing found them)")


if "Import" in globals():  # PlatformIO extra script
    Import("env")  # noqa: F821
    _proj = env.subst("$PROJECT_DIR")  # noqa: F821
    generate(env.PioPlatform().get_package_dir("framework-espidf"), _proj,  # noqa: F821
             os.path.join(_proj, "tools", "fatfs_patch", "patch_fatfs.py"))
elif __name__ == "__main__":
    _me = os.path.abspath(__file__)
    _proj = os.path.dirname(os.path.dirname(os.path.dirname(_me)))
    _idf = sys.argv[1] if len(sys.argv) > 1 else os.environ.get("IDF_PATH") or os.path.expanduser("~/.platformio/packages/framework-espidf")
    # without a framework, what tools/libs/fetch.py has made is enough for the apps
    if os.path.isdir(os.path.join(_idf, "components", "fatfs")) or not os.path.exists(os.path.join(_proj, "components", "fatfs", ".tapedeck-patch")):
        generate(_idf, _proj, _me)
