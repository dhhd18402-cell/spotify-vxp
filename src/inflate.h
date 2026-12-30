#ifndef INFLATE_H
#define INFLATE_H

/* Decompress one gzip (RFC 1952) member containing a raw DEFLATE
 * (RFC 1951) stream.  Returns 1 on success and stores the decoded length
 * in *out_len (when non-NULL).  The output buffer must be large enough for
 * the complete decoded payload; a truncated or invalid stream fails. */
int gzip_inflate(const unsigned char *in, int in_len,
                 unsigned char *out, int out_max, int *out_len);

#endif
