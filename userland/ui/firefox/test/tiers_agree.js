// tiers_agree.js: run in Firefox's JS shell on the board (obj-rio/dist/bin/js, LD_LIBRARY_PATH=/opt/rio/firefox) as
//   js <flags> tiers_agree.js 60000
// with each of: --no-ion --no-baseline --no-blinterp | --no-ion --no-baseline | --no-ion | (nothing) | --baseline-eager.
// Every one must print the same line (2026-12-27, sha256 of it b0036bcc10ee...): the baseline interpreter
// reads its operands through patch 0008's byte-wise loads, and a wrong width or sign shows here.
function mix(n) {
  var h = 2166136261, d = 0.1, big = 0;
  var a0=1,a1=2,a2=3,a3=4,a4=5,a5=6,a6=7,a7=8,a8=9,a9=10,b0=11,b1=12,b2=13,b3=14,b4=15,b5=16,b6=17,b7=18,b8=19,b9=20;
  for (var i = 0; i < n; i++) {
    h = (h ^ (i & 255)) >>> 0; h = Math.imul(h, 16777619) >>> 0;
    h = (h + 305419896) >>> 0; h = (h - 2147483647) >>> 0; h = (h ^ -559038737) >>> 0; h = (h + 70000) >>> 0; h = (h + 300) >>> 0; h = (h - 129) >>> 0;
    d = d * 1.0000001 + 3.141592653589793e-7 - 1e-300 + 123456789.125e-9;
    switch (i % 9) { case 0: h ^= a0 + b9; break; case 1: h ^= a1 * b8; break; case 2: h ^= a2 - b7; break; case 3: h ^= a3 | b6; break;
      case 4: h ^= a4 & b5; break; case 5: h ^= a5 ^ b4; break; case 6: h ^= a6 << 3; break; case 7: h ^= a7 + a8 + a9; break; default: h ^= b0 + b1 + b2 + b3; }
    if ((i & 1023) == 1023) { big += h % 65537; a9 = (a9 + 1) | 0; b9 = (b9 * 3) & 1023; }
    var s = "k" + (i % 7); h ^= s.length + s.charCodeAt(1);
    try { if (i % 5000 == 4999) throw i; } catch (e) { h ^= e; }
  }
  return [h >>> 0, big, d.toFixed(9), a9, b9].join(" ");
}
function many(a,b,c,d,e,f,g,h,i,j,k,l) { return arguments.length * 1000 + a + b * 2 + c * 3 + l * 12 + (k === undefined ? 7 : k); }
var out = mix(+scriptArgs[0]) + " | " + many(1,2,3,4,5,6,7,8,9,10,11,12) + " " + many(1,2,3) + " | " + [0x7fffffff + 1, -0x80000000 - 1, 0xffff + 1, 0xffffff + 1, 1 / 3].join(",");
print(out);
