/* ESBMC proof that the ZSTD_execSequenceFast() kernel (zstd_decompress_block.c), with
 * ZSTD_copySequence(), ZSTD_copyMatch(), ZSTD_wildcopy() and ZSTD_overlapCopy8() in
 * it, stays in bounds for any decoded sequence, given only its preconditions:
 *   - op's object holds [prefixStart, oend), prefixStart <= op <= oend
 *   - litPtr's object holds [litPtr, litLimit + WILDCOPY_OVERLENGTH), litPtr <= litLimit
 *   - dictEnd's object holds [dictEnd - dictSize, dictEnd)
 * Lengths and offset are unconstrained. Each object has the smallest size the
 * preconditions allow: any access past it is a violation. The shipped source is
 * included, not copied. Run by tests/safec-esbmc.sh. */
#define ZSTD_ESBMC 1
#include "../../lib/decompress/zstd_decompress_block.c"

/* object sizes: the loops run up to OUT_MAX / 8 times, memmove up to DICT_MAX */
#ifndef OUT_MAX
#  define OUT_MAX 80
#endif
#ifndef LIT_MAX
#  define LIT_MAX 64
#endif
#ifndef DICT_MAX
#  define DICT_MAX 16
#endif

size_t nondet_size(void);

int main(void)
{
    size_t const outSize = nondet_size(), litSize = nondet_size(), dictSize = nondet_size();
    size_t const prefixPos = nondet_size(), opPos = nondet_size(), litPos = nondet_size();
    seq_t sequence;
    BYTE *out, *lits, *dict;
    __ESBMC_assume(outSize >= 1 && outSize <= OUT_MAX);
    __ESBMC_assume(litSize >= WILDCOPY_OVERLENGTH && litSize <= LIT_MAX);
    __ESBMC_assume(dictSize <= DICT_MAX);
    __ESBMC_assume(prefixPos <= opPos && opPos <= outSize);
    __ESBMC_assume(litPos <= litSize - WILDCOPY_OVERLENGTH);
    out = (BYTE*)malloc(outSize);
    lits = (BYTE*)malloc(litSize);
    dict = (BYTE*)malloc(dictSize);
    __ESBMC_assume(out != NULL && lits != NULL && dict != NULL);
    sequence.litLength = nondet_size();
    sequence.matchLength = nondet_size();
    sequence.offset = nondet_size();
    {   size_t const r = ZSTD_execSequenceFast(out + opPos, out + outSize, sequence,
                                               lits + litPos, lits + litSize - WILDCOPY_OVERLENGTH,
                                               out + prefixPos, dict + dictSize, dictSize);
        assert(r == 0 || r == sequence.litLength + sequence.matchLength);
    }
    free(out);
    free(lits);
    free(dict);
    return 0;
}
