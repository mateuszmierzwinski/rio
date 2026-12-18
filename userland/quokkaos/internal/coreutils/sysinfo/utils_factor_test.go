package sysinfo

import (
	"math"
	"reflect"
	"testing"
)

func TestParseFactorOperand(t *testing.T) {
	if n, err := parseFactorOperand("+18446744073709551615"); err != nil || n != math.MaxUint64 {
		t.Error("the largest")
	}
	for _, s := range []string{"", "+", "-1", "1.5", "0x10", "18446744073709551616", " 1"} {
		if _, err := parseFactorOperand(s); err == nil {
			t.Errorf("%q accepted", s)
		}
	}
}

func BenchmarkParseFactorOperand(b *testing.B) {
	for b.Loop() {
		_, _ = parseFactorOperand("1000000007000000063")
	}
}

func TestPrimeFactors(t *testing.T) {
	cases := map[uint64][]uint64{
		0: nil, 1: nil, 2: {2}, 360: {2, 2, 2, 3, 3, 5}, 101 * 103: {101, 103},
		4294967291 * 4294967279: {4294967279, 4294967291},
		18446744073709551557:    {18446744073709551557},
		1 << 63:                 repeated(2, 63),
	}
	for n, want := range cases {
		if got := primeFactors(n); !reflect.DeepEqual(got, want) && (len(got) != 0 || len(want) != 0) {
			t.Errorf("primeFactors(%d) = %v, want %v", n, got, want)
		}
	}
}

// repeated is p, n times.
func repeated(p uint64, n int) []uint64 {
	out := make([]uint64, n)
	for i := range out {
		out[i] = p
	}
	return out
}

func BenchmarkPrimeFactors(b *testing.B) {
	for b.Loop() {
		primeFactors(4294967291 * 4294967279)
	}
}

func TestSplitLarge(t *testing.T) {
	if splitLarge(1) != nil || !reflect.DeepEqual(splitLarge(101), []uint64{101}) {
		t.Error("1 and a prime")
	}
	got := splitLarge(101 * 101 * 103)
	if len(got) != 3 {
		t.Errorf("%v", got)
	}
}

func BenchmarkSplitLarge(b *testing.B) {
	for b.Loop() {
		splitLarge(1000003 * 1000033)
	}
}

func TestIsPrime(t *testing.T) {
	for _, n := range []uint64{2, 3, 37, 101, 4294967291, 18446744073709551557} {
		if !isPrime(n) {
			t.Errorf("%d is prime", n)
		}
	}
	for _, n := range []uint64{0, 1, 4, 561, 3215031751, 3825123056546413051, math.MaxUint64} {
		if isPrime(n) {
			t.Errorf("%d is composite", n)
		}
	}
}

func BenchmarkIsPrime(b *testing.B) {
	for b.Loop() {
		isPrime(18446744073709551557)
	}
}

func TestPassesMillerRabin(t *testing.T) {
	if !passesMillerRabin(13, 2, 3, 2) { // 13 = 3·2² + 1
		t.Error("13 is prime")
	}
	if passesMillerRabin(15, 2, 7, 1) { // 15 = 7·2 + 1
		t.Error("2 witnesses 15")
	}
}

func BenchmarkPassesMillerRabin(b *testing.B) {
	for b.Loop() {
		passesMillerRabin(4294967291, 2, 2147483645, 1)
	}
}

func TestPollardRho(t *testing.T) {
	n := uint64(1000003 * 1000033)
	d := pollardRho(n)
	if d == 1 || d == n || n%d != 0 {
		t.Errorf("pollardRho(%d) = %d", n, d)
	}
}

func BenchmarkPollardRho(b *testing.B) {
	for b.Loop() {
		pollardRho(1000003 * 1000033)
	}
}

func TestModularArithmetic(t *testing.T) {
	if mulMod(math.MaxUint64, math.MaxUint64, 1000000007) != 114944269 {
		t.Errorf("mulMod = %d", mulMod(math.MaxUint64, math.MaxUint64, 1000000007))
	}
	if powMod(2, 10, 1000) != 24 || powMod(5, 0, 1) != 0 || powMod(3, 0, 7) != 1 {
		t.Error("powMod")
	}
	if rhoStep(math.MaxUint64-1, 1, math.MaxUint64) != 2 || rhoStep(3, 1, 7) != 3 {
		t.Errorf("rhoStep = %d %d", rhoStep(math.MaxUint64-1, 1, math.MaxUint64), rhoStep(3, 1, 7))
	}
	if gcd(12, 18) != 6 || gcd(7, 0) != 7 || gcd(0, 0) != 0 {
		t.Error("gcd")
	}
	if absDiff(3, 10) != 7 || absDiff(10, 3) != 7 || absDiff(4, 4) != 0 {
		t.Error("absDiff")
	}
}

func BenchmarkMulMod(b *testing.B) {
	for b.Loop() {
		mulMod(math.MaxUint64-5, math.MaxUint64-7, 18446744073709551557)
	}
}

func BenchmarkPowMod(b *testing.B) {
	for b.Loop() {
		powMod(2, 18446744073709551556, 18446744073709551557)
	}
}

func BenchmarkRhoStep(b *testing.B) {
	for b.Loop() {
		rhoStep(123456789, 1, 1000003*1000033)
	}
}

func BenchmarkGcd(b *testing.B) {
	for b.Loop() {
		gcd(1000003*1000033, 1000033*7)
	}
}

func BenchmarkAbsDiff(b *testing.B) {
	for b.Loop() {
		absDiff(5, 9)
	}
}
