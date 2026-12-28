package
{
	import flash.display.BitmapData;
	import flash.display.Shader;
	import flash.display.ShaderJob;
	import flash.display.ShaderJobNative;
	import flash.events.Event;
	import flash.filters.ShaderFilter;
	import flash.geom.Point;
	import flash.geom.Rectangle;
	import flash.utils.ByteArray;
	import flash.utils.Endian;

	public class T_ShaderJob
	{
		[Embed(source="pics/test_wave.pbj", mimeType="application/octet-stream")]
		private static var WavePbj:Class;

		private static function writeOp(b:ByteArray, op:int, dst:int, dinfo:int, src:int, sinfo:int, ex:int = 0):void
		{
			b.writeByte(op);
			b.writeShort(dst);
			b.writeByte(dinfo);
			b.writeShort(src);
			b.writeByte(sinfo);
			b.writeByte(ex);
		}

		private static function writeLoadF(b:ByteArray, dst:int, dmask:int, val:Number):void
		{
			b.writeByte(0x32);
			b.writeShort(dst);
			b.writeByte(dmask << 4);
			var saved:String = b.endian;
			b.endian = Endian.BIG_ENDIAN;
			b.writeFloat(val);
			b.endian = saved;
		}

		private static function buildLinearPbj():ByteArray
		{
			var b:ByteArray = new ByteArray();
			b.endian = Endian.LITTLE_ENDIAN;
			b.writeByte(0xA5); b.writeUnsignedInt(1);
			b.writeByte(0xA4); b.writeShort(6); b.writeUTFBytes("LinSmp");
			b.writeByte(0xA1); b.writeByte(1); b.writeByte(2); b.writeShort(0); b.writeByte(0xC); b.writeUTFBytes("_OutCoord"); b.writeByte(0);
			b.writeByte(0xA3); b.writeByte(0); b.writeByte(1); b.writeUTFBytes("src"); b.writeByte(0);
			b.writeByte(0xA1); b.writeByte(2); b.writeByte(1); b.writeShort(1); b.writeByte(0x8); b.writeUTFBytes("dst"); b.writeByte(0);
			// f2.rg = f0.rg * 0.5 + 0.25 -> sampleLinear(src, f2.rg) -> dst.r
			writeLoadF(b, 2, 0xC, 0.5);
			writeOp(b, 0x03, 2, 0xC1, 0, 0x10, 0);
			writeLoadF(b, 3, 0xC, 0.25);
			writeOp(b, 0x01, 2, 0xC1, 3, 0x10, 0);
			writeOp(b, 0x31, 1, 0x81, 2, 0x10, 0);
			b.position = 0;
			return b;
		}

		private static function buildSwapPbj():ByteArray
		{
			var b:ByteArray = new ByteArray();
			b.endian = Endian.LITTLE_ENDIAN;
			b.writeByte(0xA5); b.writeUnsignedInt(1);
			b.writeByte(0xA4); b.writeShort(6); b.writeUTFBytes("SwapRB");
			b.writeByte(0xA1); b.writeByte(1); b.writeByte(2); b.writeShort(0); b.writeByte(0xC); b.writeUTFBytes("_OutCoord"); b.writeByte(0);
			b.writeByte(0xA3); b.writeByte(0); b.writeByte(4); b.writeUTFBytes("src"); b.writeByte(0);
			b.writeByte(0xA1); b.writeByte(2); b.writeByte(4); b.writeShort(1); b.writeByte(0xF); b.writeUTFBytes("dst"); b.writeByte(0);
			// f2.rgba = sampleNearest(src, f0.rg); dst.r = f2.b; dst.g = f2.g * 0.5; dst.b = f2.r; dst.a = f2.a
			writeOp(b, 0x30, 2, 0xF1, 0, 0x10, 0);
			writeOp(b, 0x1D, 1, 0x80, 2, 0x80, 0);
			writeLoadF(b, 3, 0x4, 0.5);
			writeOp(b, 0x03, 3, 0x40, 2, 0x40, 0);
			writeOp(b, 0x1D, 1, 0x40, 3, 0x40, 0);
			writeOp(b, 0x1D, 1, 0x20, 2, 0x00, 0);
			writeOp(b, 0x1D, 1, 0x10, 2, 0xC0, 0);
			b.position = 0;
			return b;
		}

		public static function run():void
		{
			// 1. Embedded PBJ -> AOT compiled kernel over Vector.<Number>
			var pbjBytes:ByteArray = new WavePbj();
			var src:Vector.<Number> = new Vector.<Number>(4 * 4 * 3, true);
			var y:int, x:int;
			for (y = 0; y < 4; y++)
			{
				for (x = 0; x < 4; x++)
				{
					var idx:int = (y * 4 + x) * 3;
					src[idx] = x;
					src[idx + 1] = y;
					src[idx + 2] = x * 10 + y;
				}
			}
			var dstAot:Vector.<Number> = new Vector.<Number>(4 * 4 * 3, true);
			var shAot:Shader = new Shader(pbjBytes);
			shAot.data.src.input = src;
			shAot.data.src.width = 4;
			shAot.data.src.height = 4;
			shAot.data.scale.value = [0.25];
			shAot.data.dims.value = [3, 3];
			var jobAot:ShaderJob = new ShaderJob(shAot, dstAot, 4, 4);
			jobAot.start(true);
			var usedAot:Boolean = ShaderJobNative.lastUsedAot();
			trace("aot", usedAot, jobAot.progress,
				dstAot[0], dstAot[1], dstAot[2],
				dstAot[(1 * 4 + 1) * 3 + 2],
				dstAot[(1 * 4 + 2) * 3 + 2],
				dstAot[(2 * 4 + 1) * 3 + 2],
				dstAot[(2 * 4 + 2) * 3 + 2],
				dstAot[(3 * 4 + 3) * 3 + 2]);

			// 2. Interpreter parity: clone bytecode + trailing NOP so AOT hash misses
			var interpBytes:ByteArray = new ByteArray();
			pbjBytes.position = 0;
			interpBytes.writeBytes(pbjBytes);
			for (var k:int = 0; k < 8; k++)
			{
				interpBytes.writeByte(0);
			}
			interpBytes.position = 0;
			var dstInterp:Vector.<Number> = new Vector.<Number>(4 * 4 * 3, true);
			// Force double compact==2 on input/output too
			src[2] = 0.1 + 0.2;
			src[2] = 0;
			var shInterp:Shader = new Shader(interpBytes);
			shInterp.data.src.input = src;
			shInterp.data.src.width = 4;
			shInterp.data.src.height = 4;
			shInterp.data.scale.value = [0.25];
			shInterp.data.dims.value = [3, 3];
			new ShaderJob(shInterp, dstInterp, 4, 4).start(true);
			var usedInterpAot:Boolean = ShaderJobNative.lastUsedAot();
			var maxDiff:Number = 0;
			for (var i:int = 0; i < dstAot.length; i++)
			{
				var d:Number = dstAot[i] - dstInterp[i];
				if (d < 0) d = -d;
				if (d > maxDiff) maxDiff = d;
			}
			trace("interp", usedInterpAot, maxDiff < 0.0001);

			// 3. sampleLinear over ByteArray -> ByteArray
			var baIn:ByteArray = new ByteArray();
			baIn.endian = Endian.LITTLE_ENDIAN;
			baIn.writeFloat(0.0); baIn.writeFloat(10.0);
			baIn.writeFloat(20.0); baIn.writeFloat(30.0);
			var baOut:ByteArray = new ByteArray();
			baOut.endian = Endian.LITTLE_ENDIAN;
			var shLin:Shader = new Shader(buildLinearPbj());
			shLin.data.src.input = baIn;
			shLin.data.src.width = 2;
			shLin.data.src.height = 2;
			new ShaderJob(shLin, baOut, 2, 2).start(true);
			baOut.position = 0;
			var v0:Number = Math.round(baOut.readFloat() * 100) / 100;
			var v1:Number = Math.round(baOut.readFloat() * 100) / 100;
			var v2:Number = Math.round(baOut.readFloat() * 100) / 100;
			var v3:Number = Math.round(baOut.readFloat() * 100) / 100;
			trace("linear", baOut.length, v0, v1, v2, v3);

			// 4. In-place BitmapData alias-safe job + COMPLETE event
			var bd:BitmapData = new BitmapData(2, 1, true, 0xFF000000);
			bd.setPixel32(0, 0, 0xFFCC6432);
			bd.setPixel32(1, 0, 0x8020A0E0);
			var shSwap:Shader = new Shader(buildSwapPbj());
			shSwap.data.src.input = bd;
			var gotComplete:Boolean = false;
			var jobBd:ShaderJob = new ShaderJob(shSwap, bd, 2, 1);
			jobBd.addEventListener(Event.COMPLETE, function(e:Event):void { gotComplete = true; });
			jobBd.start(false);
			trace("bitmap", gotComplete, bd.getPixel32(0, 0).toString(16), bd.getPixel32(1, 0).toString(16));

			// 5. ShaderFilter via BitmapData.applyFilter (in-place + sub-rect + auto input 0)
			var fbd:BitmapData = new BitmapData(3, 2, true, 0xFF000000);
			fbd.setPixel32(1, 0, 0xFFCC6432);
			fbd.setPixel32(2, 0, 0x8020A0E0);
			var sf:ShaderFilter = new ShaderFilter(new Shader(buildSwapPbj()));
			sf.leftExtension = 4;
			sf.rightExtension = 2;
			var sfClone:ShaderFilter = sf.clone() as ShaderFilter;
			fbd.applyFilter(fbd, new Rectangle(1, 0, 2, 1), new Point(0, 1), sfClone);
			trace("filter", sfClone.leftExtension, fbd.getPixel32(0, 1).toString(16), fbd.getPixel32(1, 1).toString(16), fbd.getPixel32(2, 1).toString(16));

			// 6. ShaderFilter with embedded AOT PBJ (u32 -> u32 fast path)
			var abd:BitmapData = new BitmapData(4, 4, false, 0xFF204040);
			abd.setPixel(0, 1, 0x204080);
			abd.setPixel(2, 1, 0x204080);
			var shAotF:Shader = new Shader(pbjBytes);
			shAotF.data.scale.value = [0.25];
			shAotF.data.dims.value = [3, 3];
			abd.applyFilter(abd, abd.rect, new Point(0, 0), new ShaderFilter(shAotF));
			// At (1,1): cur.b=0x40/255, left+right=2*(0x80/255), *0.25 => +0x40/255 => 0x80; border (0,0) b=-1 => clamped 0x00
			trace("filter_aot", ShaderJobNative.lastUsedAot(), abd.getPixel(0, 0).toString(16), abd.getPixel(1, 1).toString(16));
		}
	}
}
