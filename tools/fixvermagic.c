/*
 * fixvermagic —— 在设备上把 ko 的 vermagic 版本段改写成当前内核的 release
 *
 * 复刻 Wind-drivers loader.c 的 fix_vermagic():
 *   - 读 /proc/version 取 "version <release>"
 *   - 找到 .modinfo 段里的 "vermagic=<版本段> <尾部>"
 *   - devlen <= 原版本段长度  -> 原地覆盖
 *   - devlen >  原版本段长度  -> 重建整段，追加到文件尾，更新 sh_offset/sh_size
 *
 * 只替换版本段，尾部（SMP preempt mod_unload modversions aarch64）原样保留。
 *
 * 用法: fixvermagic <ko> [release]
 *       release 省略时读 /proc/version
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>

static uint64_t rd64(const unsigned char *p)
{
	uint64_t v;
	memcpy(&v, p, 8);
	return v;
}

static uint32_t rd32(const unsigned char *p)
{
	uint32_t v;
	memcpy(&v, p, 4);
	return v;
}

static void wr64(unsigned char *p, uint64_t v)
{
	memcpy(p, &v, 8);
}

static int read_release(char *buf, size_t cap)
{
	FILE *f;
	char line[512];
	char *p, *e;
	size_t n;
	const char *force = getenv("FIXVM_RELEASE");

	if (force && force[0]) {
		n = strlen(force);
		if (n == 0 || n >= cap)
			return -1;
		memcpy(buf, force, n);
		buf[n] = 0;
		return 0;
	}

	f = fopen("/proc/version", "r");
	if (!f)
		return -1;
	if (!fgets(line, (int)sizeof(line), f)) {
		fclose(f);
		return -1;
	}
	fclose(f);

	p = strstr(line, "version ");
	if (!p)
		return -1;
	p += 8;
	e = strchr(p, ' ');
	n = e ? (size_t)(e - p) : strlen(p);
	if (n == 0 || n >= cap)
		return -1;
	memcpy(buf, p, n);
	buf[n] = 0;
	return 0;
}

struct modinfo_loc {
	uint64_t sh;		/* 段头在文件内的偏移 */
	uint64_t off;
	uint64_t size;
	uint64_t shoff;		/* 段表起始 */
	uint16_t es;		/* 段表项大小 */
	uint16_t n;		/* 段数量 */
};

static int find_modinfo(const unsigned char *buf, size_t len,
			struct modinfo_loc *ml)
{
	uint64_t shoff, stroff, strsz;
	uint16_t es, n, si, i;

	if (len < 64 || memcmp(buf, "\177ELF", 4) != 0)
		return -1;
	if (buf[4] != 2)	/* ELFCLASS64 */
		return -1;

	shoff = rd64(buf + 0x28);
	es = *(const uint16_t *)(buf + 0x3A);
	n = *(const uint16_t *)(buf + 0x3C);
	si = *(const uint16_t *)(buf + 0x3E);

	if (es < 64 || n == 0 || si >= n)
		return -1;
	if (shoff + (uint64_t)n * es > len)
		return -1;

	stroff = rd64(buf + shoff + (uint64_t)si * es + 0x18);
	strsz = rd64(buf + shoff + (uint64_t)si * es + 0x20);
	if (stroff + strsz > len)
		return -1;

	for (i = 0; i < n; i++) {
		uint64_t h = shoff + (uint64_t)i * es;
		uint32_t no = rd32(buf + h);
		const char *nm;

		if (no >= strsz)
			continue;
		nm = (const char *)(buf + stroff + no);
		if (strncmp(nm, ".modinfo", 9) == 0) {
			ml->sh = h;
			ml->off = rd64(buf + h + 0x18);
			ml->size = rd64(buf + h + 0x20);
			ml->shoff = shoff;
			ml->es = es;
			ml->n = n;
			if (ml->off + ml->size > len)
				return -1;
			return 0;
		}
	}
	return -1;
}

int main(int argc, char **argv)
{
	const char tag[] = "vermagic=";
	const size_t taglen = sizeof(tag) - 1;
	char release[160];
	struct modinfo_loc ml;
	unsigned char *buf = NULL, *nb, *val, *blob = NULL;
	size_t len, devlen, toklen = 0, suflen, pos, end, bn = 0;
	unsigned char sufbuf[128];
	int fd;

	if (argc < 2) {
		fprintf(stderr, "用法: %s <ko> [release]\n", argv[0]);
		return 2;
	}

	if (argc >= 3)
		snprintf(release, sizeof(release), "%s", argv[2]);
	else if (read_release(release, sizeof(release)) != 0) {
		fprintf(stderr, "读 /proc/version 失败\n");
		return 1;
	}

	devlen = strlen(release);
	if (devlen == 0 || devlen >= sizeof(sufbuf)) {
		fprintf(stderr, "release 不合法: %zu\n", devlen);
		return 1;
	}

	fd = open(argv[1], O_RDONLY);
	if (fd < 0) {
		fprintf(stderr, "open %s: %s\n", argv[1], strerror(errno));
		return 1;
	}
	len = (size_t)lseek(fd, 0, SEEK_END);
	if (len < 64) {
		close(fd);
		return 1;
	}
	buf = malloc(len + 4096);
	if (!buf) {
		close(fd);
		return 1;
	}
	lseek(fd, 0, SEEK_SET);
	if (read(fd, buf, len) != (ssize_t)len) {
		close(fd);
		free(buf);
		return 1;
	}
	close(fd);

	val = memmem(buf, len, tag, taglen);
	if (!val) {
		fprintf(stderr, "没找到 vermagic=\n");
		free(buf);
		return 1;
	}
	val += taglen;

	while ((size_t)(val - buf) + toklen < len &&
	       val[toklen] != ' ' && val[toklen] != 0)
		toklen++;
	if ((size_t)(val - buf) + toklen >= len) {
		fprintf(stderr, "vermagic 格式异常\n");
		free(buf);
		return 1;
	}

	suflen = strnlen((const char *)(val + toklen),
			 len - (size_t)(val - buf) - toklen);
	if (suflen >= sizeof(sufbuf)) {
		fprintf(stderr, "vermagic 尾部过长\n");
		free(buf);
		return 1;
	}
	memcpy(sufbuf, val + toklen, suflen);
	sufbuf[suflen] = 0;

	fprintf(stderr, "当前 vermagic 版本段: %.*s\n", (int)toklen, val);
	fprintf(stderr, "目标 release      : %s\n", release);

	if (toklen == devlen && memcmp(val, release, devlen) == 0) {
		fprintf(stderr, "已一致，无需修改\n");
		free(buf);
		return 0;
	}

	if (devlen <= toklen) {
		/* 原地覆盖，剩余部分用 0 填 */
		memset(val, 0, toklen);
		memcpy(val, release, devlen);
		fd = open(argv[1], O_WRONLY | O_TRUNC);
		if (fd < 0) {
			free(buf);
			return 1;
		}
		if (write(fd, buf, len) != (ssize_t)len) {
			close(fd);
			free(buf);
			return 1;
		}
		close(fd);
		fprintf(stderr, "原地改写完成（%zu -> %zu 字节）\n", toklen, devlen);
		free(buf);
		return 0;
	}

	/* 需要变长：重建 .modinfo 段 */
	if (find_modinfo(buf, len, &ml) != 0) {
		fprintf(stderr, "找不到 .modinfo 段\n");
		free(buf);
		return 1;
	}

	blob = malloc(ml.size + devlen + suflen + 256);
	if (!blob) {
		free(buf);
		return 1;
	}

	pos = ml.off;
	end = ml.off + ml.size;

	/*
	 * 先按常规方式重建(保留所有条目)。
	 * 如果放不下(新 vermagic 更长), 再丢弃 parm= 描述重新拼一次:
	 * parm= 只是 sysfs 里显示的参数说明文本, 删掉不影响模块功能,
	 * 但能腾出两百多字节, 让整段可以原地写入而不必搬到文件末尾。
	 */
	while (pos < end) {
		const unsigned char *e = buf + pos;
		size_t elen = strnlen((const char *)e, end - pos);

		if (elen == 0)
			break;
		if (strncmp((const char *)e, tag, taglen) == 0) {
			bn += (size_t)snprintf((char *)blob + bn,
					       ml.size + devlen + suflen + 256 - bn,
					       "%s%s%s", tag, release,
					       (const char *)sufbuf) + 1;
		} else {
			memcpy(blob + bn, e, elen);
			bn += elen;
			blob[bn++] = 0;
		}
		pos += elen + 1;
	}
	while (bn & 7)
		blob[bn++] = 0;

	if (bn > ml.size) {
		size_t b2 = 0;

		pos = ml.off;
		while (pos < end) {
			const unsigned char *e = buf + pos;
			size_t elen = strnlen((const char *)e, end - pos);

			if (elen == 0)
				break;
			if (strncmp((const char *)e, "parm=", 5) == 0) {
				/* 丢弃参数描述 */
			} else if (strncmp((const char *)e, tag, taglen) == 0) {
				b2 += (size_t)snprintf((char *)blob + b2,
						       ml.size + devlen + suflen + 256 - b2,
						       "%s%s%s", tag, release,
						       (const char *)sufbuf) + 1;
			} else {
				memcpy(blob + b2, e, elen);
				b2 += elen;
				blob[b2++] = 0;
			}
			pos += elen + 1;
		}
		while (b2 & 7)
			blob[b2++] = 0;
		fprintf(stderr, "  丢弃 parm= 描述以腾出空间: %llu -> %llu 字节\n",
			(unsigned long long)bn, (unsigned long long)b2);
		bn = b2;
	}

	/*
	 * 优先原地扩展: 若 .modinfo 段尾部到下一个段之间有空隙,
	 * 直接在原位写入并只改 sh_size, 保持段位置不变。
	 * 内核 module_add_modinfo_attrs() 遍历该段时对位置更"无感",
	 * 比把段搬到文件末尾安全得多。
	 */
	{
		uint64_t next_off = len;
		uint16_t k;

		for (k = 0; k < ml.n; k++) {
			uint64_t o = ml.shoff + (uint64_t)k * ml.es;
			uint64_t soff = rd64(buf + o + 0x18);

			if (soff > ml.off && soff < next_off)
				next_off = soff;
		}

		if (ml.off + bn <= next_off) {
			memcpy(buf + ml.off, blob, bn);
			wr64(buf + ml.sh + 0x20, bn);
			fd = open(argv[1], O_WRONLY | O_TRUNC);
			if (fd < 0) { free(blob); free(buf); return 1; }
			if (write(fd, buf, len) != (ssize_t)len) {
				close(fd); free(blob); free(buf); return 1;
			}
			close(fd);
			fprintf(stderr, "原地扩展 .modinfo 完成（段 %llu -> %llu 字节，文件大小不变）\n",
				(unsigned long long)ml.size, (unsigned long long)bn);
			free(blob);
			free(buf);
			return 0;
		}
	}

	{
		size_t newoff = (len + 7) & ~(size_t)7;
		uint64_t o64 = newoff, s64 = bn;

		nb = realloc(buf, newoff + bn);
		if (!nb) {
			free(blob);
			free(buf);
			return 1;
		}
		memset(nb + len, 0, newoff - len);
		memcpy(nb + newoff, blob, bn);
		free(blob);

		wr64(nb + ml.sh + 0x18, o64);
		wr64(nb + ml.sh + 0x20, s64);

		fd = open(argv[1], O_WRONLY | O_TRUNC);
		if (fd < 0) {
			free(nb);
			return 1;
		}
		if (write(fd, nb, newoff + bn) != (ssize_t)(newoff + bn)) {
			close(fd);
			free(nb);
			return 1;
		}
		close(fd);
		fprintf(stderr, "重建 .modinfo 完成（段 %llu -> %llu 字节，文件 %zu -> %zu）\n",
			(unsigned long long)ml.size, (unsigned long long)bn,
			len, newoff + bn);
		free(nb);
	}

	return 0;
}