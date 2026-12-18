/* Run only on the 68040 ROM machine, where System 7 runs in supervisor mode. */
#include <Gestalt.h>
#include <stdio.h>

static unsigned long ptest(void *addr)
{
    unsigned long old, result;
    asm volatile("movec %%dfc,%0\n\t"
                 "movec %3,%%dfc\n\t"
                 "ptestr (%2)\n\t"
                 "movec %%mmusr,%1\n\t"
                 "movec %0,%%dfc"
                 : "=&d"(old), "=d"(result) : "a"(addr), "d"(5L) : "memory");
    return result;
}

int main(void)
{
    FILE *out = fopen("Host:test_results.txt", "w");
    if(!out)
        return 1;
    long cpu = -1, fpu = -1, mmu = -1;
    Gestalt(gestaltProcessorType, &cpu);
    Gestalt(gestaltFPUType, &fpu);
    Gestalt(gestaltMMUType, &mmu);
    fprintf(out, "cpu=%ld fpu=%ld mmu=%ld\n", cpu, fpu, mmu);
    int hardware = cpu == gestalt68040 && fpu == gestalt68040FPU;
    fprintf(out, "%s 68040 and integral FPU\n", hardware ? "PASS" : "FAIL");
    if(!hardware)
        goto done;
    unsigned long tc, srp, urp;
    asm volatile("movec %%tc,%0\n\tmovec %%srp,%1\n\tmovec %%urp,%2"
                 : "=d"(tc), "=d"(srp), "=d"(urp));
    fprintf(out, "TC=%08lx SRP=%08lx URP=%08lx\n", tc, srp, urp);
    fprintf(out, "%s 040 MMU and enabled 4 KiB translation\n",
            mmu == gestalt68040MMU && tc == 0x8000 ? "PASS" : "FAIL");
    fprintf(out, "%s shared aligned page root\n",
            srp && !(srp & 511) && srp == urp ? "PASS" : "FAIL");
    if(tc & 0x8000)
    {
        unsigned long status = ptest(&cpu);
        fprintf(out, "PTEST stack=%08lx addr=%p\n", status, &cpu);
        fprintf(out, "%s stack page resident and identity mapped\n",
                (status & 0xfffff003UL) == (((unsigned long)&cpu & ~4095UL) | 1)
                    ? "PASS" : "FAIL");
    }
done:
    fprintf(out, "---\n");
    return fclose(out);
}
