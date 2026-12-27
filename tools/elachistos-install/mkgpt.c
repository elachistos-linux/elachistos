#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/stat.h>

#ifndef BLKGETSIZE64
#define BLKGETSIZE64 _IOR(0x12, 114, size_t)
#define BLKRRPART _IO(0x12, 95)
#endif

typedef unsigned char uchar;

static uint32_t crctab[256];

static void
mkcrc(void)
{
	uint32_t c;
	int i, j;

	for (i = 0; i < 256; i++) {
		c = i;
		for (j = 0; j < 8; j++)
			c = c & 1 ? 0xedb88320 ^ (c >> 1) : c >> 1;
		crctab[i] = c;
	}
}

static uint32_t
crc(uchar *p, int n)
{
	uint32_t c = 0xffffffff;

	while (n-- > 0)
		c = crctab[(c ^ *p++) & 0xff] ^ (c >> 8);
	return c ^ 0xffffffff;
}

static void
put16(uchar *p, uint16_t v)
{
	p[0] = v;
	p[1] = v >> 8;
}

static void
put32(uchar *p, uint32_t v)
{
	put16(p, v);
	put16(p + 2, v >> 16);
}

static void
put64(uchar *p, uint64_t v)
{
	put32(p, v);
	put32(p + 4, v >> 32);
}

static void
guid(uchar *g, char *s)
{
	unsigned b[16];
	static int ord[16] = { 3, 2, 1, 0, 5, 4, 7, 6, 8, 9, 10, 11, 12, 13, 14, 15 };
	int i;

	sscanf(s, "%2x%2x%2x%2x-%2x%2x-%2x%2x-%2x%2x-%2x%2x%2x%2x%2x%2x",
		&b[0], &b[1], &b[2], &b[3], &b[4], &b[5], &b[6], &b[7],
		&b[8], &b[9], &b[10], &b[11], &b[12], &b[13], &b[14], &b[15]);
	for (i = 0; i < 16; i++)
		g[ord[i]] = b[i];
}

static void
rnd(int fd, uchar *g)
{
	if (read(fd, g, 16) != 16) {
		perror("mkgpt: urandom");
		exit(1);
	}
	g[7] = (g[7] & 0x0f) | 0x40;
	g[8] = (g[8] & 0x3f) | 0x80;
}

static void
pguid(uchar *g)
{
	printf("%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x\n",
		g[3], g[2], g[1], g[0], g[5], g[4], g[7], g[6],
		g[8], g[9], g[10], g[11], g[12], g[13], g[14], g[15]);
}

static void
name(uchar *p, char *s)
{
	while (*s) {
		put16(p, *s++);
		p += 2;
	}
}

static void
wr(int fd, uint64_t lba, uchar *p, size_t n)
{
	if (pwrite(fd, p, n, lba * 512) != (ssize_t)n) {
		perror("mkgpt: write");
		exit(1);
	}
}

static void
header(uchar *h, uchar *disk, uint64_t cur, uint64_t alt, uint64_t ent, uint64_t n, uint32_t ecrc)
{
	memset(h, 0, 512);
	memcpy(h, "EFI PART", 8);
	put32(h + 8, 0x00010000);
	put32(h + 12, 92);
	put64(h + 24, cur);
	put64(h + 32, alt);
	put64(h + 40, 34);
	put64(h + 48, n - 34);
	memcpy(h + 56, disk, 16);
	put64(h + 72, ent);
	put32(h + 80, 128);
	put32(h + 84, 128);
	put32(h + 88, ecrc);
	put32(h + 16, crc(h, 92));
}

static uint64_t
get64(uchar *p)
{
	uint64_t v = 0;
	int i;

	for (i = 7; i >= 0; i--)
		v = v << 8 | p[i];
	return v;
}

static int
partuuid(char *dev, int part)
{
	uchar h[512], e[128];
	int fd;

	if ((fd = open(dev, O_RDONLY)) < 0) {
		perror(dev);
		return 1;
	}
	if (pread(fd, h, 512, 512) != 512 || memcmp(h, "EFI PART", 8)) {
		fprintf(stderr, "mkgpt: %s has no gpt\n", dev);
		return 1;
	}
	if (part < 1 || part > (int)(h[80] | h[81] << 8) ||
	    pread(fd, e, 128, get64(h + 72) * 512 + (part - 1) * 128) != 128 ||
	    !memcmp(e, (uchar[16]){0}, 16)) {
		fprintf(stderr, "mkgpt: no partition %d\n", part);
		return 1;
	}
	close(fd);
	pguid(e + 16);
	return 0;
}

int
main(int argc, char *argv[])
{
	static uchar ents[128 * 128], h[512], mbr[512], zero[1 << 20];
	uchar disk[16], *e;
	uint64_t n, size, espend, rootstart, rootend;
	struct stat st;
	int fd, ufd, esp, root = 0;

	if (argc == 4 && !strcmp(argv[1], "-p"))
		return partuuid(argv[2], atoi(argv[3]));
	if (argc < 3 || argc > 4 || (esp = atoi(argv[2])) < 32 || (argc == 4 && (root = atoi(argv[3])) < 64)) {
		fprintf(stderr, "usage: mkgpt disk espmib [rootmib]\n       mkgpt -p disk part\n");
		return 1;
	}
	if ((fd = open(argv[1], O_RDWR)) < 0 || fstat(fd, &st) < 0) {
		perror(argv[1]);
		return 1;
	}
	size = st.st_size;
	if (S_ISBLK(st.st_mode) && ioctl(fd, BLKGETSIZE64, &size) < 0) {
		perror("mkgpt: size");
		return 1;
	}
	n = size / 512;
	espend = 2048 + (uint64_t)esp * 2048 - 1;
	rootstart = espend + 1;
	rootend = root ? rootstart + (uint64_t)root * 2048 - 1 : n - 34;
	if (rootend < rootstart + 2048 * 64 || (root && rootend + 2048 * 64 > n - 34)) {
		fprintf(stderr, "mkgpt: disk too small\n");
		return 1;
	}
	mkcrc();
	if ((ufd = open("/dev/urandom", O_RDONLY)) < 0) {
		perror("mkgpt: urandom");
		return 1;
	}
	wr(fd, 0, zero, sizeof zero);
	wr(fd, n - 2048, zero, sizeof zero);
	wr(fd, rootstart, zero, sizeof zero);
	if (root)
		wr(fd, rootend + 1, zero, sizeof zero);

	memset(mbr, 0, 512);
	mbr[446 + 2] = 2;
	mbr[446 + 4] = 0xee;
	mbr[446 + 5] = 0xff;
	mbr[446 + 6] = 0xff;
	mbr[446 + 7] = 0xff;
	put32(mbr + 446 + 8, 1);
	put32(mbr + 446 + 12, n - 1 > 0xffffffff ? 0xffffffff : n - 1);
	mbr[510] = 0x55;
	mbr[511] = 0xaa;
	wr(fd, 0, mbr, 512);

	rnd(ufd, disk);
	e = ents;
	guid(e, "C12A7328-F81F-11D2-BA4B-00A0C93EC93B");
	rnd(ufd, e + 16);
	put64(e + 32, 2048);
	put64(e + 40, espend);
	name(e + 56, "efi");
	e += 128;
	guid(e, "0FC63DAF-8483-4772-8E79-3D69D8477DE4");
	rnd(ufd, e + 16);
	put64(e + 32, rootstart);
	put64(e + 40, rootend);
	name(e + 56, "elachistos");
	if (root) {
		e += 128;
		guid(e, "933AC7E1-2EB4-4F13-B844-0E14E2AEF915");
		rnd(ufd, e + 16);
		put64(e + 32, rootend + 1);
		put64(e + 40, n - 34);
		name(e + 56, "home");
	}

	wr(fd, 2, ents, sizeof ents);
	header(h, disk, 1, n - 1, 2, n, crc(ents, sizeof ents));
	wr(fd, 1, h, 512);
	wr(fd, n - 33, ents, sizeof ents);
	header(h, disk, n - 1, 1, n - 33, n, crc(ents, sizeof ents));
	wr(fd, n - 1, h, 512);
	fsync(fd);
	if (S_ISBLK(st.st_mode))
		ioctl(fd, BLKRRPART);
	close(fd);
	pguid(ents + 128 + 16);
	return 0;
}
