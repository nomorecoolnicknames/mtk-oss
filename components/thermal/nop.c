// SPDX-License-Identifier: Apache-2.0
/*
 * Reference "no daemon" for the thermal component.
 *
 * SPEC.md section 6 shows that CPU trips, the 117 C reset and the modem uplink
 * throttle are driven inside the kernel, and that the two remaining jobs of
 * the stock programs (SIGIO to network/CCCI throttling and the framework
 * broadcast) sit behind coolers nothing binds on the reference phone; the
 * third program cannot load its library. The only bytes the stock binaries
 * write to the kernel are their own PIDs.
 *
 * The replacement is therefore to run nothing. This file gives the
 * differential test something to run over the same virtual device tree so the
 * "writes nothing" claim has a program behind it. Android.mk does not install
 * it; see README.md and SPEC.md "Deliberate differences".
 */

#include <stdio.h>

int main(void) {
    fputs("thermal: no daemon (SPEC.md section 6)\n", stderr);
    return 0;
}
