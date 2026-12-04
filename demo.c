#include "ox_driver_user.h"

int main(void)
{
    OX_CTX ctx;
    int t = open("/dev/null", O_RDONLY);
    if (t < 0) return 1;

    if (ox_attach(&ctx, t, 12345) != 0) {
        printf("attach failed\n");
        return 1;
    }

    uint64_t base = 0;
    ox_module_base(ctx.fd, 12345, "libUE4.so", &base);
    printf("base=%llx\n", (unsigned long long)base);

    uint64_t hp = 0;
    uint64_t offs[] = { 0x1000, 0x18, 0x2b0, 0x8 };
    ox_read_ptr_chain(ctx.fd, base, offs, 4, &hp, sizeof(hp));
    printf("hp=%llx\n", (unsigned long long)hp);

    ox_write_u32(ctx.fd, hp, 100);
    uint32_t v = 0;
    ox_read_u32(ctx.fd, hp, &v);
    printf("v=%u\n", v);

    float vec[3];
    ox_read_floats(ctx.fd, hp + 0x10, vec, 3);

    ox_touch_bind(ctx.fd, "fts_ts");
    ox_touch_down(ctx.fd, 540, 1200, OX_TOUCH_LAYOUT_LEGACY);
    ox_touch_move(ctx.fd, 550, 1210, OX_TOUCH_LAYOUT_LEGACY);
    ox_touch_up(ctx.fd, 550, 1210, OX_TOUCH_LAYOUT_LEGACY);
    ox_touch_unbind(ctx.fd);

    ox_detach(&ctx);
    close(t);
    return 0;
}
