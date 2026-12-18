package sysinfo

import (
	"math/bits"
	"slices"
	"strconv"
	"strings"
)

// smallPrimes are tried by division before anything cleverer.
var smallPrimes = []uint64{2, 3, 5, 7, 11, 13, 17, 19, 23, 29, 31, 37, 41, 43, 47, 53, 59, 61, 67, 71, 73, 79, 83, 89, 97}

// millerRabinBases make Miller-Rabin exact for every 64-bit number.
var millerRabinBases = []uint64{2, 3, 5, 7, 11, 13, 17, 19, 23, 29, 31, 37}

// parseFactorOperand reads one of factor's numbers: an unsigned decimal
// that fits 64 bits, an optional leading +.
func parseFactorOperand(s string) (uint64, error) {
	digits := strings.TrimPrefix(s, "+")
	if digits == "" || strings.Trim(digits, decimalDigits) != "" {
		return 0, errInvalidNumber
	}
	return strconv.ParseUint(digits, 10, 64)
}

// primeFactors is n's prime factors in ascending order, repeated as often
// as they divide it; none for 0 and 1, as factor prints.
func primeFactors(n uint64) []uint64 {
	var out []uint64
	if n < 2 {
		return out
	}
	for _, p := range smallPrimes {
		for n%p == 0 {
			out = append(out, p)
			n /= p
		}
	}
	out = append(out, splitLarge(n)...)
	slices.Sort(out)
	return out
}

// splitLarge is the prime factors of n, which has no factor below 100:
// none for 1, n for a prime, otherwise the factors of a divisor rho finds
// and of the cofactor.
func splitLarge(n uint64) []uint64 {
	switch {
	case n == 1:
		return nil
	case isPrime(n):
		return []uint64{n}
	}
	d := pollardRho(n)
	return append(splitLarge(d), splitLarge(n/d)...)
}

// isPrime is a deterministic Miller-Rabin test for any 64-bit n.
func isPrime(n uint64) bool {
	if n < 2 {
		return false
	}
	for _, p := range millerRabinBases {
		if n%p == 0 {
			return n == p
		}
	}
	d, r := n-1, 0
	for d%2 == 0 {
		d, r = d/2, r+1
	}
	for _, a := range millerRabinBases {
		if !passesMillerRabin(n, a, d, r) {
			return false
		}
	}
	return true
}

// passesMillerRabin reports whether a fails to witness that n (= d·2^r + 1)
// is composite.
func passesMillerRabin(n, a, d uint64, r int) bool {
	x := powMod(a, d, n)
	if x == 1 || x == n-1 {
		return true
	}
	for range r - 1 {
		x = mulMod(x, x, n)
		if x == n-1 {
			return true
		}
	}
	return false
}

// pollardRho is a non-trivial divisor of the odd composite n, by Pollard's
// rho with Floyd's cycle finding, trying constants until one splits n.
func pollardRho(n uint64) uint64 {
	for c := uint64(1); ; c++ {
		x, y, d := uint64(2), uint64(2), uint64(1)
		for d == 1 {
			x = rhoStep(x, c, n)
			y = rhoStep(rhoStep(y, c, n), c, n)
			d = gcd(absDiff(x, y), n)
		}
		if d != n {
			return d
		}
	}
}

// rhoStep is x² + c mod n.
func rhoStep(x, c, n uint64) uint64 {
	s, carry := bits.Add64(mulMod(x, x, n), c, 0)
	if carry != 0 || s >= n {
		s -= n
	}
	return s
}

// mulMod is a·b mod m without overflow.
func mulMod(a, b, m uint64) uint64 {
	hi, lo := bits.Mul64(a, b)
	_, rem := bits.Div64(hi%m, lo, m)
	return rem
}

// powMod is b^e mod m.
func powMod(b, e, m uint64) uint64 {
	result := uint64(1) % m
	b %= m
	for ; e > 0; e >>= 1 {
		if e&1 == 1 {
			result = mulMod(result, b, m)
		}
		b = mulMod(b, b, m)
	}
	return result
}

// gcd is the greatest common divisor.
func gcd(a, b uint64) uint64 {
	for b != 0 {
		a, b = b, a%b
	}
	return a
}

// absDiff is |a − b|.
func absDiff(a, b uint64) uint64 {
	if a > b {
		return a - b
	}
	return b - a
}
