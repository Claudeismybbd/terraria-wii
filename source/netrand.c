// TerraView - System.Random from .NET (Knuth's subtractive generator), exactly as Terraria
// 1.0.6.1 uses it for WorldGen.genRand. Same seed, same numbers as the PC.
#include "netrand.h"

#define MBIG  2147483647
#define MSEED 161803398

void netrand_seed(NetRand *r, int seed) {
	int subtraction = (seed == (-2147483647 - 1)) ? 2147483647 : (seed < 0 ? -seed : seed);
	int mj = MSEED - subtraction;
	r->seedArray[55] = mj;
	int mk = 1;
	for (int i = 1; i < 55; i++) {
		int ii = (21 * i) % 55;
		r->seedArray[ii] = mk;
		mk = mj - mk;
		if (mk < 0) mk += MBIG;
		mj = r->seedArray[ii];
	}
	for (int k = 1; k < 5; k++)
		for (int i = 1; i < 56; i++) {
			r->seedArray[i] -= r->seedArray[1 + (i + 30) % 55];
			if (r->seedArray[i] < 0) r->seedArray[i] += MBIG;
		}
	r->inext = 0;
	r->inextp = 21;
}

static int internal_sample(NetRand *r) {
	int locINext = r->inext, locINextp = r->inextp;
	if (++locINext >= 56) locINext = 1;
	if (++locINextp >= 56) locINextp = 1;
	int retVal = r->seedArray[locINext] - r->seedArray[locINextp];
	if (retVal == MBIG) retVal--;
	if (retVal < 0) retVal += MBIG;
	r->seedArray[locINext] = retVal;
	r->inext = locINext;
	r->inextp = locINextp;
	return retVal;
}

double netrand_sample(NetRand *r) { return internal_sample(r) * (1.0 / MBIG); }

// Random.Next(): 0 .. 2147483646
int netrand_next(NetRand *r) { return internal_sample(r); }

// Random.Next(max): 0 .. max-1
int netrand_next_max(NetRand *r, int max) { return (int)(netrand_sample(r) * max); }

// .NET 4's GetSampleForLargeRange, used when the range doesn't fit an int
static double large_sample(NetRand *r) {
	int result = internal_sample(r);
	if (internal_sample(r) % 2 == 0) result = -result;
	double d = result;
	d += 2147483646.0;
	d /= 2.0 * 2147483647.0 - 1;
	return d;
}

// Random.Next(min, max): min .. max-1
int netrand_next_range(NetRand *r, int min, int max) {
	if (min > max) return min;                       // .NET throws; the game never does this
	long long range = (long long)max - min;
	if (range <= 2147483647LL) return (int)(netrand_sample(r) * range) + min;
	return (int)((long long)(large_sample(r) * range) + min);
}

double netrand_next_double(NetRand *r) { return netrand_sample(r); }
