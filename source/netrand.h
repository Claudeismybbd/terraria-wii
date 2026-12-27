// TerraView - .NET's System.Random, so world generation picks the same numbers as the PC game
#ifndef TERRAVIEW_NETRAND_H
#define TERRAVIEW_NETRAND_H
typedef struct { int seedArray[56]; int inext, inextp; } NetRand;
void   netrand_seed(NetRand *r, int seed);
int    netrand_next(NetRand *r);                       // Next()
int    netrand_next_max(NetRand *r, int max);          // Next(max)
int    netrand_next_range(NetRand *r, int min, int max);   // Next(min, max)
double netrand_next_double(NetRand *r);                // NextDouble()
double netrand_sample(NetRand *r);
#endif
