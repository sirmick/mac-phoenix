/* In A/UX: gcc -static probe.c -o probe. Expected stdout "ok", status 9. */
extern int errno;

int main(void)
{
    write(1, "ok", 2);
    if (write(99, "x", 1) != -1) return 5;
    return errno;
}
