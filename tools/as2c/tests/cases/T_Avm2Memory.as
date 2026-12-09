package
{
	import avm2.intrinsics.memory.*;
	import flash.system.ApplicationDomain;
	import flash.utils.ByteArray;

	// avm2.intrinsics.memory (ASC 2.0): the domain memory operators are always little-endian,
	// ignore the ByteArray's endian, do not move its position, and sign-extend as the opcodes do.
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
			si16(0x1234, 20);
			trace(m[20], m[21], li16(20));
			trace(sxi8(0xFF), sxi16(0xFFFF), sxi1(1));

			var d:ByteArray = new ByteArray();
			d.length = 8;
			ApplicationDomain.currentDomain.domainMemory = d;
			sf64(1.5, 0);
			trace(lf64(0));
		}
	}
}
