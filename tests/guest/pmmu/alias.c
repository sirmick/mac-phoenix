/* MacPhoenix quadra-pmmu only. Mirror the stack's 32 MiB region through
 * an unused root slot. No Toolbox calls while the alias is installed. */
#include <stdio.h>

static int alias_test(void)
{
    volatile unsigned long value = 0x12345678;
    unsigned long addr = (unsigned long)&value;
    volatile unsigned long *root;
    unsigned long tc;
    asm volatile("movec %%tc,%0\n\tmovec %%srp,%1" : "=d"(tc), "=a"(root));
    if(tc != 0x8000 || !root || root[127] || !(root[addr >> 25] & 2))
        return 0;

    volatile unsigned long *alias = (volatile unsigned long *)(addr | 0xfe000000UL);
    root[127] = root[addr >> 25];
    asm volatile("pflusha" ::: "memory");
    unsigned long read_back = *alias;
    *alias = 0xabcdef01;
    root[127] = 0;
    asm volatile("pflusha" ::: "memory");
    return read_back == 0x12345678 && value == 0xabcdef01;
}

int main(void)
{
    FILE *out = fopen("Host:test_results.txt", "w");
    if(!out)
        return 1;
    fprintf(out, "%s read and write through a second logical address\n---\n",
            alias_test() ? "PASS" : "FAIL");
    return fclose(out);
}
