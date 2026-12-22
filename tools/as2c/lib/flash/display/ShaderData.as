// flash.display.ShaderData: the inputs and parameters of a Shader, set by name (dynamic).
// Parses the Pixel Bender bytecode (.pbj) metadata header so callers can read/write
// shader.data.<param>.value and shader.data.<input>.input without null dereferences.
package flash.display
{
	import flash.utils.ByteArray;
	import flash.utils.Endian;

	public final dynamic class ShaderData
	{
		public function ShaderData(byteCode:ByteArray = null)
		{
			if (byteCode == null || byteCode.length < 6)
				return;
			var savedPos:uint = byteCode.position;
			var savedEndian:String = byteCode.endian;
			byteCode.endian = Endian.LITTLE_ENDIAN;
			byteCode.position = 0;
			var lastParam:ShaderParameter = null;
			while (byteCode.bytesAvailable > 0)
			{
				var op:uint = byteCode.readUnsignedByte();
				if (op == 0xA5)
				{
					if (byteCode.bytesAvailable < 4)
						break;
					byteCode.position += 4;
				}
				else if (op == 0xA4)
				{
					if (byteCode.bytesAvailable < 2)
						break;
					var nlen:uint = byteCode.readUnsignedShort();
					if (byteCode.bytesAvailable < nlen)
						break;
					byteCode.position += nlen;
				}
				else if (op == 0xA0 || op == 0xA2)
				{
					if (byteCode.bytesAvailable < 2)
						break;
					var mtype:uint = byteCode.readUnsignedByte();
					var key:String = readCStr(byteCode);
					var val:* = readValue(byteCode, mtype);
					if (op == 0xA2 && lastParam != null)
					{
						lastParam[key] = val;
						if (key == "defaultValue")
							lastParam.value = (val is Array) ? val : [val];
					}
				}
				else if (op == 0xA1)
				{
					if (byteCode.bytesAvailable < 6)
						break;
					var qual:uint = byteCode.readUnsignedByte();
					var ptype:uint = byteCode.readUnsignedByte();
					var reg:uint = byteCode.readUnsignedShort();
					byteCode.readUnsignedByte(); // mask
					var pname:String = readCStr(byteCode);
					if ((qual == 1 || qual == 2) && pname != "_OutCoord")
					{
						var sp:ShaderParameter = new ShaderParameter();
						sp.index = int(reg & 0x7FFF);
						sp.type = paramTypeName(ptype);
						sp.value = [];
						this[pname] = sp;
						lastParam = sp;
					}
					else
					{
						lastParam = null;
					}
				}
				else if (op == 0xA3)
				{
					if (byteCode.bytesAvailable < 3)
						break;
					var tidx:uint = byteCode.readUnsignedByte();
					var tch:uint = byteCode.readUnsignedByte();
					var tname:String = readCStr(byteCode);
					var si:ShaderInput = new ShaderInput();
					si.index = int(tidx);
					si.channels = int(tch);
					this[tname] = si;
					lastParam = null;
				}
				else
				{
					break;
				}
			}
			byteCode.endian = savedEndian;
			byteCode.position = savedPos;
		}

		private static function readCStr(b:ByteArray):String
		{
			var s:String = "";
			while (b.bytesAvailable > 0)
			{
				var c:uint = b.readUnsignedByte();
				if (c == 0)
					break;
				s += String.fromCharCode(c);
			}
			return s;
		}

		private static function paramTypeName(t:uint):String
		{
			switch (t)
			{
				case 0x01: return "float";
				case 0x02: return "float2";
				case 0x03: return "float3";
				case 0x04: return "float4";
				case 0x05: return "matrix2x2";
				case 0x06: return "matrix3x3";
				case 0x07: return "matrix4x4";
				case 0x08: return "int";
				case 0x09: return "int2";
				case 0x0A: return "int3";
				case 0x0B: return "int4";
				case 0x0C: return "string";
				case 0x0D: return "bool";
				case 0x0E: return "bool2";
				case 0x0F: return "bool3";
				case 0x10: return "bool4";
			}
			return "float";
		}

		private static function readValue(b:ByteArray, t:uint):*
		{
			var i:int;
			var arr:Array;
			if (t == 0x0C)
				return readCStr(b);
			if (t >= 0x01 && t <= 0x04)
			{
				arr = [];
				for (i = 0; i < int(t); i++)
					arr.push(b.bytesAvailable >= 4 ? b.readFloat() : 0);
				return t == 1 ? arr[0] : arr;
			}
			if (t >= 0x05 && t <= 0x07)
			{
				var cnt:int = t == 5 ? 4 : (t == 6 ? 9 : 16);
				arr = [];
				for (i = 0; i < cnt; i++)
					arr.push(b.bytesAvailable >= 4 ? b.readFloat() : 0);
				return arr;
			}
			if (t >= 0x08 && t <= 0x0B)
			{
				var icnt:int = int(t - 7);
				arr = [];
				for (i = 0; i < icnt; i++)
					arr.push(b.bytesAvailable >= 2 ? b.readShort() : 0);
				return icnt == 1 ? arr[0] : arr;
			}
			if (t >= 0x0D && t <= 0x10)
			{
				var bcnt:int = int(t - 0x0C);
				arr = [];
				for (i = 0; i < bcnt; i++)
					arr.push(b.bytesAvailable >= 1 ? (b.readUnsignedByte() != 0) : false);
				return bcnt == 1 ? arr[0] : arr;
			}
			return null;
		}
	}
}
