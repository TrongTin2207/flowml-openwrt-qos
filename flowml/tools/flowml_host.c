/* Host runner of the policy code: flowml_host MODEL.blob RINGS.bin OUT.bin
 * RINGS.bin: windows of n_pkts u32 capture records. OUT.bin per window: u8 cls, u8 conf, pad[6], s64 feat[n_feat]. */
#include <stdio.h>
#include <stdlib.h>
#include "../include/flowml_eval.h"

int main(int argc, char **argv)
{
	FILE *f, *fo; long len; void *blob; struct flowml_model m; static struct flowml_scratch sc;
	u32 ring[FLOWML_MAX_PKTS]; s64 feats[FLOWML_MAX_FEATURES]; int n, ret; unsigned long nwin = 0;

	if (argc < 4) return 2;
	f = fopen(argv[1], "rb"); if (!f) { perror(argv[1]); return 1; }
	fseek(f, 0, SEEK_END); len = ftell(f); rewind(f); blob = malloc(len);
	if (fread(blob, 1, len, f) != (size_t)len) return 1;
	fclose(f);
	ret = flowml_blob_validate(blob, len);
	if (ret) { fprintf(stderr, "validate: %d\n", ret); return 1; }
	flowml_model_map(blob, len, &m); n = argc > 4 ? atoi(argv[4]) : m.h->n_pkts;
	f = fopen(argv[2], "rb"); fo = fopen(argv[3], "wb"); if (!f || !fo) { perror("open"); return 1; }
	while (fread(ring, 4, n, f) == (size_t)n) {
		u8 o[8] = { 0 };
		flowml_features(&m, &sc, ring, n, feats); flowml_predict(&m, feats, &o[0], &o[1]);
		fwrite(o, 1, 8, fo); fwrite(feats, 8, m.h->n_feat, fo); nwin++;
	}
	fclose(fo);
	fprintf(stderr, "flowml_host: %lu windows, n=%d, feats=%d\n", nwin, n, m.h->n_feat);
	return 0;
}
