# libgsm: GSM 06.10 for the wifitalkie

The coder of libgsm 1.0.22, by Jutta Degener and Carsten Bormann, TU Berlin,
from https://www.quut.com/gsm/gsm-1.0.22.tar.gz (sha256
f0072e91f6bb85a878b2f6dbf4a0b7c850c4deb8049d554c65340b3bf69df0ac), the same
that Ubuntu packages as libgsm1 and my.sbitx.net decodes with. Its terms are
in COPYRIGHT, which must stay with it.

Only the coder is here: src/ add, code, decode, gsm_create, gsm_decode,
gsm_destroy, gsm_encode, long_term, lpc, preprocess, rpe, short_term, table;
inc/ gsm.h, private.h, proto.h, unproto.h. They are as they came, but for
config.h, which is ours (it says why). Arduino builds every file under the
sketch's src/; the Makefile builds them for the host tests.

voip.c sends ten frames of 33 bytes to a packet, 200 ms (PROTOCOL.md in
zbitxre, "GSM, for mobile data").
