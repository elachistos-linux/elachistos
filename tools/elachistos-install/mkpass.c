#include <stdio.h>
#include <string.h>
#include <unistd.h>

int
main(void)
{
	static char set[] = "./0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";
	unsigned char r[16];
	char pw[256] = "", salt[32] = "$6$", *h;
	FILE *f;
	int i;

	if (!fgets(pw, sizeof pw, stdin))
		return 1;
	pw[strcspn(pw, "\n")] = 0;
	if (!pw[0] || !(f = fopen("/dev/urandom", "r")) || fread(r, 1, sizeof r, f) != sizeof r)
		return 1;
	fclose(f);
	for (i = 0; i < 16; i++)
		salt[3 + i] = set[r[i] & 63];
	strcpy(salt + 19, "$");
	if (!(h = crypt(pw, salt)) || strncmp(h, "$6$", 3))
		return 1;
	return puts(h) < 0;
}
