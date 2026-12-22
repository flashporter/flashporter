// avm2.intrinsics.memory: the AVM2's domain memory operators (ASC 2.0 writes them as ordinary calls
// and the player inlines them). domainMemory is the ByteArray of ApplicationDomain.currentDomain.
// The operators are always LITTLE-ENDIAN whatever the ByteArray's endian says and they do not move its
// position. li8 and li16 have no sign, as in the player (sxi8 / sxi16 are there to give one).
// Flash Player's signatures: li*(addr), si*/sf*(value, addr). The work is in C (as3/bytes.c).
package avm2.intrinsics.memory
{
	public function li8(addr:int):int { return NativeMemory.li8(addr); }
	public function li16(addr:int):int { return NativeMemory.li16(addr); }
	public function li32(addr:int):int { return NativeMemory.li32(addr); }
	public function lf32(addr:int):Number { return NativeMemory.lf32(addr); }
	public function lf64(addr:int):Number { return NativeMemory.lf64(addr); }

	public function si8(value:int, addr:int):void { NativeMemory.si8(value, addr); }
	public function si16(value:int, addr:int):void { NativeMemory.si16(value, addr); }
	public function si32(value:int, addr:int):void { NativeMemory.si32(value, addr); }
	public function sf32(value:Number, addr:int):void { NativeMemory.sf32(value, addr); }
	public function sf64(value:Number, addr:int):void { NativeMemory.sf64(value, addr); }

	public function sxi1(value:int):int { return value << 31 >> 31; }
	public function sxi8(value:int):int { return value << 24 >> 24; }
	public function sxi16(value:int):int { return value << 16 >> 16; }

	public function casi32(addr:int, expectedVal:int, newVal:int):int
	{
		var old:int = li32(addr);
		if (old == expectedVal)
			si32(newVal, addr);
		return old;
	}

	public function mfence():void
	{
	}
}
