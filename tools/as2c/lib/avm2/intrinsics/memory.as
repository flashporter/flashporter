// avm2.intrinsics.memory: the AVM2's domain memory operators (ASC 2.0 writes them as ordinary calls
// and the player inlines them). domainMemory is the ByteArray of ApplicationDomain.currentDomain.
// The operators are always LITTLE-ENDIAN whatever the ByteArray's endian says, they do not move its
// position, and they sign-extend as the opcodes do (an Alchemy / CrossBridge program assumes a
// little-endian memory). Flash Player's signatures: li*(addr), si*/sf*(value, addr).
package avm2.intrinsics.memory
{
	import flash.system.ApplicationDomain;
	import flash.utils.ByteArray;

	// one buffer for the float <-> bits conversions, made once (no allocation per call)
	internal var _scratch:ByteArray;

	internal function scratch():ByteArray
	{
		if (_scratch == null)
			_scratch = new ByteArray();
		_scratch.endian = "littleEndian";
		_scratch.position = 0;
		return _scratch;
	}

	internal function domain():ByteArray
	{
		var memory:Object = ApplicationDomain.currentDomain.domainMemory;
		if (memory == null)
			throw new RangeError("Error #1506: the supplied index is out of bounds: domainMemory is not set.");
		return memory as ByteArray;
	}

	public function li8(addr:int):int
	{
		return domain()[addr] << 24 >> 24;
	}

	public function li16(addr:int):int
	{
		var m:ByteArray = domain();
		return (m[addr] | (m[addr + 1] << 8)) << 16 >> 16;
	}

	public function li32(addr:int):int
	{
		var m:ByteArray = domain();
		return m[addr] | (m[addr + 1] << 8) | (m[addr + 2] << 16) | (m[addr + 3] << 24);
	}

	public function lf32(addr:int):Number
	{
		var s:ByteArray = scratch();
		s.writeInt(li32(addr));
		s.position = 0;
		return s.readFloat();
	}

	public function lf64(addr:int):Number
	{
		var s:ByteArray = scratch();
		s.writeInt(li32(addr));
		s.writeInt(li32(addr + 4));
		s.position = 0;
		return s.readDouble();
	}

	public function si8(value:int, addr:int):void
	{
		domain()[addr] = value;
	}

	public function si16(value:int, addr:int):void
	{
		var m:ByteArray = domain();
		m[addr] = value;
		m[addr + 1] = value >> 8;
	}

	public function si32(value:int, addr:int):void
	{
		var m:ByteArray = domain();
		m[addr] = value;
		m[addr + 1] = value >> 8;
		m[addr + 2] = value >> 16;
		m[addr + 3] = value >> 24;
	}

	public function sf32(value:Number, addr:int):void
	{
		var s:ByteArray = scratch();
		s.writeFloat(value);
		s.position = 0;
		si32(s.readInt(), addr);
	}

	public function sf64(value:Number, addr:int):void
	{
		var s:ByteArray = scratch();
		s.writeDouble(value);
		s.position = 0;
		si32(s.readInt(), addr);
		si32(s.readInt(), addr + 4);
	}

	public function sxi1(value:int):int
	{
		return value << 31 >> 31;
	}

	public function sxi8(value:int):int
	{
		return value << 24 >> 24;
	}

	public function sxi16(value:int):int
	{
		return value << 16 >> 16;
	}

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
