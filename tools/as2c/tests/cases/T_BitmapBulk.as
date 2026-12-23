package
{
	import flash.display.BitmapData;
	import flash.geom.Rectangle;
	import flash.utils.ByteArray;
	import flash.utils.Endian;

	// 2026-12-23: BitmapData.getPixels, setPixels, copyPixelsToByteArray, getVector and setVector were not there (CLOP, Run 3, Fire
	// Particles). The bytes are left at their end by getPixels (Adobe's example sets position = 0 before setPixels); only the part of
	// the rectangle that is inside the picture counts; too few bytes: EOFError #2030.
	public class T_BitmapBulk
	{
		public static function run():void
		{
			var a:BitmapData = new BitmapData(4, 3, true, 0);
			a.setPixel32(1, 1, 0xFF102030);
			a.setPixel32(2, 1, 0x80FF0000);
			a.setPixel32(3, 2, 0xFF00FF00);
			var bytes:ByteArray = a.getPixels(new Rectangle(1, 1, 9, 9));
			trace(bytes.length, bytes.position, bytes[0], bytes[1], bytes[2], bytes[3]);
			var b:BitmapData = new BitmapData(4, 3, false, 0x123456);
			bytes.position = 0;
			b.setPixels(new Rectangle(0, 0, 3, 2), bytes);
			trace(bytes.position, hex(b, 0, 0), hex(b, 1, 0), hex(b, 2, 0), hex(b, 2, 1), hex(b, 3, 0), hex(b, 0, 2));
			var little:ByteArray = new ByteArray();
			little.endian = Endian.LITTLE_ENDIAN;
			little.writeByte(7);
			a.copyPixelsToByteArray(new Rectangle(1, 1, 1, 1), little);
			trace(little.length, little[0], little[1], little[2], little[3], little[4]);
			var v:Vector.<uint> = a.getVector(a.rect);
			trace(v.length, v[5].toString(16), v[0], v[11].toString(16));
			v[0] = 0xFFABCDEF;
			b.setVector(b.rect, v);
			trace(hex(b, 0, 0), hex(b, 1, 1), hex(b, 3, 2), hex(b, 1, 0));
			trace(a.getVector(new Rectangle(5, 5, 2, 2)).length, a.getPixels(new Rectangle(0, 0, 0, 0)).length);
			var few:ByteArray = new ByteArray();
			few.writeUnsignedInt(0xFF010203);
			few.position = 0;
			try
			{
				b.setPixels(new Rectangle(0, 0, 2, 1), few);
			}
			catch (e:Error)
			{
				trace(e.errorID, hex(b, 0, 0));
			}
			try
			{
				b.setVector(b.rect, new Vector.<uint>(3));
			}
			catch (e:Error)
			{
				trace(e.errorID);
			}
			var u:* = b;
			trace(u.getPixels(new Rectangle(0, 0, 2, 2)).length, u.getVector(new Rectangle(0, 0, 2, 1)).length);
		}

		private static function hex(b:BitmapData, x:int, y:int):String
		{
			return b.getPixel32(x, y).toString(16);
		}
	}
}
