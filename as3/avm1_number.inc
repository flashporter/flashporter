/* A number as text in an AS1/AS2 movie (included by avm1.c): 15 digits, where ActionScript 3 writes the shortest ones that
   read back the same. 0.1 + 0.2 is "0.3", 1 / 3 is "0.333333333333333", 1e15 is "1e+15", 0.000001 is "1e-6". Flash takes the
   digits off one by one, so the last one can differ from a correctly rounded one: the same steps are done here.

   Adapted to C from IsaacRecomp
   (rt/core.cpp, numToString: https://github.com/whylurking/IsaacRecomp), itself a port of Ruffle's core/src/avm1/value.rs.
   Both are MIT:

     Copyright (c) 2026 whylurking
     Copyright (c) 2018-2022 Ruffle LLC <ruffle@ruffle.rs> and Ruffle contributors
                             (https://github.com/ruffle-rs/ruffle/graphs/contributors)

     Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated
     documentation files (the "Software"), to deal in the Software without restriction, including without limitation the
     rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to
     permit persons to whom the Software is furnished to do so, subject to the following conditions:

     The above copyright notice and this permission notice shall be included in all copies or substantial portions of
     the Software.

     THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO
     THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
     AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF
     CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS
     IN THE SOFTWARE. */

static Number avm1_shifted(Number v, int exp)
{
	Number base = 10;
	bool down = exp < 0;
	for (unsigned e = (unsigned)abs(exp); e > 0; e >>= 1) {
		if (e & 1) {
			v = down ? v / base : v * base;
		}
		base *= base;
	}
	return v;
}

/* the next digit of m, which is 0 <= m < 10 */
static char avm1_digit(Number *m)
{
	int d = (int)*m;
	*m = (*m - d) * 10;
	return (char)('0' + d);
}

static const char *avm1_num_str(Number n)
{
	enum { DIGITS = 15 };
	if (activeVm == NULL || isnan(n) || isinf(n) || (n == as3_floor(n) && fabs(n) <= 2147483648.0)) {
		return NULL; /* the same as in ActionScript 3 */
	}
	char out[48], *o = out;
	if (n < 0) {
		n = -n;
		*o++ = '-';
	}
	char *first = o;
	int binary;
	frexp(n, &binary);
	int exp = (int)round((binary - 1) * 0.301029995663981);
	Number m = avm1_shifted(n, -exp);
	if ((int)m == 0) {
		m = avm1_shifted(n, -(--exp));
	}
	if ((int)m >= 10) {
		m = avm1_shifted(n, -(++exp));
	}
	*o++ = '0'; /* (room for the last digit's rounding: 9.99... -> 10) */
	int whole = exp >= 0 && exp < DIGITS ? exp + 1 : exp < 0 && exp >= -5 ? 0 : 1, written = 0;
	if (whole == 0) {
		*o++ = '0'; /* 0.000ddd */
		*o++ = '.';
		for (int i = exp + 1; i < 0; i++) {
			*o++ = '0';
		}
	}
	for (; written < DIGITS; written++) {
		if (written == whole && whole > 0) {
			*o++ = '.';
		}
		*o++ = avm1_digit(&m);
	}
	if (avm1_digit(&m) >= '5') {
		for (char *c = o - 1; c >= first; c--) {
			if (*c == '9') {
				*c = '0';
			} else if (*c != '.') {
				(*c)++;
				break;
			}
		}
	}
	if (whole < DIGITS) {
		while (o[-1] == '0') {
			o--;
		}
		o -= o[-1] == '.';
	}
	*o = 0;
	char *start = first;
	while (start[0] == '0' && start[1] != '.' && start[1] != 0) {
		start++;
	}
	if (exp >= DIGITS || exp < -5) {
		if (start[0] == '1' && start[1] == '0') { /* 9.99... became 10 */
			start[1] = 0;
			exp++;
		}
		o = start + strlen(start);
		snprintf(o, sizeof out - (size_t)(o - out), "e%+d", exp);
	}
	if (start != first) {
		memmove(first, start, strlen(start) + 1);
	}
	return as3_strdup(out);
}
