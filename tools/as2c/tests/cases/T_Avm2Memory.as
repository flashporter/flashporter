package
{
	import avm2.intrinsics.memory.*;
	import flash.system.ApplicationDomain;
	import flash.utils.ByteArray;

	// avm2.intrinsics.memory (ASC 2.0): the domain memory operators are always little-endian,
	// ignore the ByteArray's endian, do not move its position. li8 and li16 have no sign (the opcodes sxi8 / sxi16 give it).
	public class T_Avm2Memory
	{
		public static function run():void
		{
			var m:ByteArray = new ByteArray();
			m.length = 64;
			m.endian = "bigEndian"; // the operators are little-endian whatever this says
			ApplicationDomain.currentDomain.domainMemory = m;

			si8(-2, 0);
			si16(0x1234, 1);
			si32(0x89ABCDEF, 3);
			sf32(1.5, 7);
			trace(m[0], m[1], m[2], m[3], m[4], m[5], m[6], m[7], m[8], m[9], m[10]);
			trace(li8(0), li16(1), li32(3), lf32(7));
			m.position = 33;
			trace(li32(3), m.position);
			si16(0x8182, 16);
			trace(li16(16), sxi16(li16(16)), sxi8(li8(16)));
			si16(0x1234, 20);
			trace(m[20], m[21], li16(20));
			trace(sxi8(0xFF), sxi16(0xFFFF), sxi1(1));

			var d:ByteArray = new ByteArray();
			d.length = 8;
			ApplicationDomain.currentDomain.domainMemory = d;
			sf64(1.5, 0);
			trace(lf64(0));

			// a memory in pages (large): across the edge of a page (65472 bytes), and where nothing was written
			var big:ByteArray = new ByteArray();
			big.length = 400000;
			ApplicationDomain.currentDomain.domainMemory = big;
			for (var at:int = 65468; at <= 65472; at++) {
				si32(0x89ABCDEF, at);
				if (uint(li32(at)) != 0x89ABCDEF || li8(at + 3) != 0x89)
					trace("wrong at", at);
			}
			sf64(-2.25, 130940);
			trace(lf64(130940), li32(300000), li8(399999));
			for each (var bad:int in [399997, 400000, -1]) {
				try {
					li32(bad);
					trace("read", bad);
				} catch (e:RangeError) {
					trace(bad, e.errorID);
				}
			}
			try {
				si16(1, 399999);
			} catch (e2:RangeError) {
				trace("write", e2.errorID);
			}
		}
	}
}
