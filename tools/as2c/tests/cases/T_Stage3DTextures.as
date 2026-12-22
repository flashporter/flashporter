package
{
	import com.adobe.utils.AGALMiniAssembler;
	import flash.display.BitmapData;
	import flash.display.Stage;
	import flash.display.Stage3D;
	import flash.display3D.Context3D;
	import flash.display3D.Context3DBlendFactor;
	import flash.display3D.Context3DProgramType;
	import flash.display3D.Context3DStencilAction;
	import flash.display3D.Context3DTextureFormat;
	import flash.display3D.Context3DTriangleFace;
	import flash.display3D.Context3DCompareMode;
	import flash.display3D.Context3DVertexBufferFormat;
	import flash.display3D.IndexBuffer3D;
	import flash.display3D.Program3D;
	import flash.display3D.VertexBuffer3D;
	import flash.display3D.textures.Texture;
	import flash.events.Event;
	import flash.geom.Matrix3D;
	import flash.utils.ByteArray;
	import flash.utils.getTimer;

	// The second half of T_Stage3D: texture formats, wrapping, dynamic textures, the stencil, the stage's four slots and
	// an unknown opcode, which must be skipped without breaking the next draw.
	public class T_Stage3DTextures
	{
		private static var context:Context3D;
		private static var assembler:AGALMiniAssembler;

		public static function run():void
		{
			var stage:Stage = new Stage(64, 64);
			var stage3D:Stage3D = stage.stage3Ds[0];
			var created:Boolean = false;
			stage3D.addEventListener("context3DCreate", function(e:Event):void { created = true; });
			stage3D.requestContext3D("baseline");
			stage.enterFrame();
			context = stage3D.context3D;
			trace("context:", created, context != null, stage3D.visible);
			context.configureBackBuffer(64, 64, 0, false);
			context.setCulling(Context3DTriangleFace.NONE);
			assembler = new AGALMiniAssembler();
			bytesFour();
			texturedWrap();
			textureAlpha();
			textureByteArray();
			stencil();
			unknownOpcode();
			slots(stage);
		}

		// the stage's pixels to clip space: x in [0, 64] -> [-1, 1], y down
		private static function orthographic():Matrix3D
		{
			var data:Vector.<Number> = new Vector.<Number>(16);
			data[0] = 2 / 64;
			data[5] = -2 / 64;
			data[10] = 1;
			data[15] = 1;
			data[12] = -1;
			data[13] = 1;
			return new Matrix3D(data);
		}

		private static function near(color:uint, red:int, green:int, blue:int, tolerance:int):Boolean
		{
			var r:int = (color >> 16) & 255;
			var g:int = (color >> 8) & 255;
			var b:int = color & 255;
			return Math.abs(r - red) <= tolerance && Math.abs(g - green) <= tolerance && Math.abs(b - blue) <= tolerance;
		}

		// one opcode: a screen-covering triangle with a pass-through vertex program, the fragment
		// program's result read back from the middle pixel, compared to the wanted colour
		private static function check(name:String, fragment:String, constants:Vector.<Number>,
			red:int, green:int, blue:int, version:int = 1):void
		{
			var program:Program3D = context.createProgram();
			program.upload(assembler.assemble("vertex", "mov op, va0"),
				assembler.assemble("fragment", fragment, version));
			context.setProgram(program);
			context.setProgramConstantsFromVector(Context3DProgramType.FRAGMENT, 0, constants);
			var buffer:VertexBuffer3D = context.createVertexBuffer(3, 2);
			// front-facing (positive area, as the rasterizer's barycentrics need): covers the buffer
			buffer.uploadFromVector(new <Number>[-1, -1, -1, 3, 3, -1], 0, 3);
			context.setVertexBufferAt(0, buffer, 0, Context3DVertexBufferFormat.FLOAT_2);
			var indices:IndexBuffer3D = context.createIndexBuffer(3);
			indices.uploadFromVector(new <uint>[0, 1, 2], 0, 3);
			context.setCulling(Context3DTriangleFace.NONE);
			context.setBlendFactors(Context3DBlendFactor.ONE, Context3DBlendFactor.ZERO);
			context.clear(0, 0, 0, 1);
			context.drawTriangles(indices, 0, 1);
			var picture:BitmapData = new BitmapData(64, 64, false, 0);
			context.drawToBitmapData(picture);
			var got:uint = picture.getPixel32(32, 32);
			trace(name + ":", near(got, red, green, blue, 1) ? "ok" : "bad " + got.toString(16));
		}

		private static function bytesFour():void
		{
			var program:Program3D = context.createProgram();
			program.upload(assembler.assemble("vertex", "m44 op, va0, vc0\nmov v0, va1"),
				assembler.assemble("fragment", "mov oc, v0"));
			context.setProgram(program);
			var pos:VertexBuffer3D = context.createVertexBuffer(3, 2);
			pos.uploadFromVector(new <Number>[8.5, 8.5, 56.5, 8.5, 32.5, 56.5], 0, 3);
			var col:VertexBuffer3D = context.createVertexBuffer(3, 1);
			var packed:ByteArray = new ByteArray();
			for (var i:int = 0; i < 3; i++) {
				packed.writeByte(64); packed.writeByte(128); packed.writeByte(191); packed.writeByte(255);
			}
			col.uploadFromByteArray(packed, 0, 0, 3);
			context.setVertexBufferAt(0, pos, 0, Context3DVertexBufferFormat.FLOAT_2);
			context.setVertexBufferAt(1, col, 0, Context3DVertexBufferFormat.BYTES_4);
			var indices:IndexBuffer3D = context.createIndexBuffer(3);
			indices.uploadFromVector(new <uint>[0, 1, 2], 0, 3);
			context.setProgramConstantsFromMatrix(Context3DProgramType.VERTEX, 0, orthographic(), true);
			context.setBlendFactors(Context3DBlendFactor.ONE, Context3DBlendFactor.ZERO);
			context.clear(0, 0, 0, 1);
			context.drawTriangles(indices, 0, 1);
			var picture:BitmapData = new BitmapData(64, 64, false, 0);
			context.drawToBitmapData(picture);
			var got:uint = picture.getPixel32(32, 24);
			trace("bytes4:", near(got, 64, 128, 191, 1) ? "ok" : "bad " + got.toString(16));
		}

		private static function texturedWrap():void
		{
			var tile:BitmapData = new BitmapData(2, 2, true, 0);
			tile.setPixel32(0, 0, 0xFFFF0000);
			tile.setPixel32(1, 0, 0xFF00FF00);
			tile.setPixel32(0, 1, 0xFF0000FF);
			tile.setPixel32(1, 1, 0xFFFFFFFF);
			var texture:Texture = context.createTexture(2, 2, Context3DTextureFormat.BGRA, false);
			texture.uploadFromBitmapData(tile);
			context.setTextureAt(0, texture);
			var buffer:VertexBuffer3D = context.createVertexBuffer(4, 4);
			buffer.uploadFromVector(new <Number>[
				0, 0, 1.25, 1.25, 64, 0, 1.25, 1.25,
				0, 64, 1.25, 1.25, 64, 64, 1.25, 1.25], 0, 4);
			context.setVertexBufferAt(0, buffer, 0, Context3DVertexBufferFormat.FLOAT_2);
			context.setVertexBufferAt(1, buffer, 2, Context3DVertexBufferFormat.FLOAT_2);
			var indices:IndexBuffer3D = context.createIndexBuffer(6);
			indices.uploadFromVector(new <uint>[0, 1, 2, 2, 1, 3], 0, 6);
			context.setProgramConstantsFromMatrix(Context3DProgramType.VERTEX, 0, orthographic(), true);
			context.setBlendFactors(Context3DBlendFactor.ONE, Context3DBlendFactor.ZERO);
			var picture:BitmapData = new BitmapData(64, 64, false, 0);
			var program:Program3D = context.createProgram();
			program.upload(assembler.assemble("vertex", "m44 op, va0, vc0\nmov v0, va1"),
				assembler.assemble("fragment", "tex oc, v0, fs0 <2d,clamp_u_repeat_v,nearest,mipnone>"));
			context.setProgram(program);
			context.clear(0, 0, 0, 1);
			context.drawTriangles(indices, 0, 2);
			context.drawToBitmapData(picture);
			var clampU:uint = picture.getPixel32(32, 32);
			trace("wrap clamp_u_repeat_v:", near(clampU, 0, 255, 0, 1) ? "ok" : "bad " + clampU.toString(16));
			program.upload(assembler.assemble("vertex", "m44 op, va0, vc0\nmov v0, va1"),
				assembler.assemble("fragment", "tex oc, v0, fs0 <2d,repeat_u_clamp_v,nearest,mipnone>"));
			context.clear(0, 0, 0, 1);
			context.drawTriangles(indices, 0, 2);
			context.drawToBitmapData(picture);
			var clampV:uint = picture.getPixel32(32, 32);
			trace("wrap repeat_u_clamp_v:", near(clampV, 0, 0, 255, 1) ? "ok" : "bad " + clampV.toString(16));
		}

		// a BitmapData's upload is premultiplied: white with alpha 0 adds nothing, at the first upload and at a later one
		private static function textureAlpha():void
		{
			var tile:BitmapData = new BitmapData(2, 2, true, 0x00FFFFFF);
			tile.setPixel32(1, 1, 0x80FFFFFF);
			var texture:Texture = context.createTexture(2, 2, Context3DTextureFormat.BGRA, false);
			texture.uploadFromBitmapData(tile);
			context.setTextureAt(0, texture);
			context.setBlendFactors(Context3DBlendFactor.ONE, Context3DBlendFactor.ONE_MINUS_SOURCE_ALPHA);
			var buffer:VertexBuffer3D = context.createVertexBuffer(4, 4);
			buffer.uploadFromVector(new <Number>[
				0, 0, 0, 0, 64, 0, 1, 0,
				0, 64, 0, 1, 64, 64, 1, 1], 0, 4);
			context.setVertexBufferAt(0, buffer, 0, Context3DVertexBufferFormat.FLOAT_2);
			context.setVertexBufferAt(1, buffer, 2, Context3DVertexBufferFormat.FLOAT_2);
			var indices:IndexBuffer3D = context.createIndexBuffer(6);
			indices.uploadFromVector(new <uint>[0, 1, 2, 2, 1, 3], 0, 6);
			var program:Program3D = context.createProgram();
			program.upload(assembler.assemble("vertex", "m44 op, va0, vc0\nmov v0, va1"),
				assembler.assemble("fragment", "tex oc, v0, fs0 <2d,clamp,nearest,mipnone>"));
			context.setProgram(program);
			var picture:BitmapData = new BitmapData(64, 64, false, 0);
			for (var i:int = 0; i < 2; i++)
			{
				context.clear(0, 0, 0, 1);
				context.drawTriangles(indices, 0, 2);
				context.drawToBitmapData(picture);
				var none:uint = picture.getPixel32(16, 16);
				var half:uint = picture.getPixel32(48, 48);
				trace("texture bitmap alpha", i, near(none, 0, 0, 0, 1) && near(half, 128, i == 0 ? 128 : 0, i == 0 ? 128 : 0, 2) ? "ok" :
					"bad " + none.toString(16) + " " + half.toString(16));
				tile.setPixel32(0, 0, 0x0000FFFF);
				tile.setPixel32(1, 1, 0x80FF0000);
				texture.uploadFromBitmapData(tile);
			}
			trace("texture bitmap alpha, the source:", tile.getPixel32(1, 1).toString(16));
			context.setBlendFactors(Context3DBlendFactor.ONE, Context3DBlendFactor.ZERO);
		}

		private static function textureByteArray():void
		{
			var program:Program3D = context.createProgram();
			program.upload(assembler.assemble("vertex", "m44 op, va0, vc0\nmov v0, va1"),
				assembler.assemble("fragment", "tex oc, v0, fs0 <2d,clamp,nearest,mipnone>"));
			context.setProgram(program);
			var buffer:VertexBuffer3D = context.createVertexBuffer(4, 4);
			buffer.uploadFromVector(new <Number>[
				0, 0, 0, 0, 64, 0, 1, 0,
				0, 64, 0, 1, 64, 64, 1, 1], 0, 4);
			context.setVertexBufferAt(0, buffer, 0, Context3DVertexBufferFormat.FLOAT_2);
			context.setVertexBufferAt(1, buffer, 2, Context3DVertexBufferFormat.FLOAT_2);
			var indices:IndexBuffer3D = context.createIndexBuffer(6);
			indices.uploadFromVector(new <uint>[0, 1, 2, 2, 1, 3], 0, 6);
			context.setProgramConstantsFromMatrix(Context3DProgramType.VERTEX, 0, orthographic(), true);
			context.setBlendFactors(Context3DBlendFactor.ONE, Context3DBlendFactor.ZERO);
			context.setCulling(Context3DTriangleFace.NONE);
			var picture:BitmapData = new BitmapData(64, 64, false, 0);

			var texture:Texture = context.createTexture(2, 2, Context3DTextureFormat.BGRA, false);
			var bytes:ByteArray = new ByteArray();
			// BGRA bytes: red, green, blue, white
			bytes.writeByte(0); bytes.writeByte(0); bytes.writeByte(255); bytes.writeByte(255);
			bytes.writeByte(0); bytes.writeByte(255); bytes.writeByte(0); bytes.writeByte(255);
			bytes.writeByte(255); bytes.writeByte(0); bytes.writeByte(0); bytes.writeByte(255);
			bytes.writeByte(255); bytes.writeByte(255); bytes.writeByte(255); bytes.writeByte(255);
			texture.uploadFromByteArray(bytes, 0, 0);
			context.setTextureAt(0, texture);
			context.clear(0, 0, 0, 1);
			context.drawTriangles(indices, 0, 2);
			context.drawToBitmapData(picture);
			var texels:Boolean = picture.getPixel32(16, 16) == 0xFFFF0000 && picture.getPixel32(48, 16) == 0xFF00FF00 &&
				picture.getPixel32(16, 48) == 0xFF0000FF && picture.getPixel32(48, 48) == 0xFFFFFFFF;
			trace("texture bytes bgra:", texels ? "ok" : "bad");

			var hf:Texture = context.createTexture(1, 1, Context3DTextureFormat.RGBA_HALF_FLOAT, false);
			var hb:ByteArray = new ByteArray();
			// RGBA half floats: 1.0 (0x3C00), 0.5 (0x3800), 0.0, 1.0
			hb.writeByte(0x00); hb.writeByte(0x3C);
			hb.writeByte(0x00); hb.writeByte(0x38);
			hb.writeByte(0x00); hb.writeByte(0x00);
			hb.writeByte(0x00); hb.writeByte(0x3C);
			hf.uploadFromByteArray(hb, 0, 0);
			context.setTextureAt(0, hf);
			context.clear(0, 0, 0, 1);
			context.drawTriangles(indices, 0, 2);
			context.drawToBitmapData(picture);
			var half:uint = picture.getPixel32(32, 32);
			trace("texture half float:", near(half, 255, 128, 0, 1) ? "ok" : "bad " + half.toString(16));

			// uncompressed ATF (raw BGRA, format 0): new file header (16 bytes) + 2x2 pixels
			var atf:Texture = context.createTexture(2, 2, Context3DTextureFormat.BGRA, false);
			var ab:ByteArray = new ByteArray();
			ab.writeByte(65); ab.writeByte(84); ab.writeByte(70); // "ATF"
			for (var z:int = 0; z < 3; z++) { ab.writeByte(0); }
			ab.writeByte(255); // new file version at [6]
			for (var y2:int = 0; y2 < 5; y2++) { ab.writeByte(0); }
			ab.writeByte(0); ab.writeByte(1); ab.writeByte(1); ab.writeByte(1); // format 0, 2x2, 1 texture
			ab.writeByte(0); ab.writeByte(0); ab.writeByte(255); ab.writeByte(255);
			ab.writeByte(0); ab.writeByte(255); ab.writeByte(0); ab.writeByte(255);
			ab.writeByte(255); ab.writeByte(0); ab.writeByte(0); ab.writeByte(255);
			ab.writeByte(255); ab.writeByte(255); ab.writeByte(255); ab.writeByte(255);
			atf.uploadCompressedTextureFromByteArray(ab, 0, false);
			context.setTextureAt(0, atf);
			context.clear(0, 0, 0, 1);
			context.drawTriangles(indices, 0, 2);
			context.drawToBitmapData(picture);
			var atfOk:Boolean = picture.getPixel32(16, 16) == 0xFFFF0000 && picture.getPixel32(48, 16) == 0xFF00FF00 &&
				picture.getPixel32(16, 48) == 0xFF0000FF && picture.getPixel32(48, 48) == 0xFFFFFFFF;
			trace("texture atf raw:", atfOk ? "ok" : "bad");

			// compressed ATF (old header, raw block data): DXT empty, PVRTC empty, ETC1 block:
			// individual mode, base colors R=15/G=0/B=0, table 0, pixel index 0 (+2) -> ~(255,2,2)
			var catf:Texture = context.createTexture(4, 4, Context3DTextureFormat.COMPRESSED, false);
			var cb:ByteArray = new ByteArray();
			cb.writeByte(65); cb.writeByte(84); cb.writeByte(70); // "ATF"
			cb.writeByte(0); cb.writeByte(0); cb.writeByte(27);    // old header length (not enforced)
			cb.writeByte(3); cb.writeByte(2); cb.writeByte(2); cb.writeByte(1); // block compressed, 4x4, 1 mip
			cb.writeByte(0); cb.writeByte(0); cb.writeByte(0);     // DXT block length 0
			cb.writeByte(0); cb.writeByte(0); cb.writeByte(0);     // PVRTC block length 0
			cb.writeByte(0); cb.writeByte(0); cb.writeByte(8);     // ETC1 block length 8
			cb.writeByte(255); cb.writeByte(0); cb.writeByte(0); cb.writeByte(0);
			cb.writeByte(0); cb.writeByte(0); cb.writeByte(0); cb.writeByte(0);
			catf.uploadCompressedTextureFromByteArray(cb, 0, false);
			context.setTextureAt(0, catf);
			context.clear(0, 0, 0, 1);
			context.drawTriangles(indices, 0, 2);
			context.drawToBitmapData(picture);
			var etcGot:uint = picture.getPixel32(32, 32);
			trace("texture atf etc1:", near(etcGot, 255, 2, 2, 3) ? "ok" : "bad " + etcGot.toString(16));

			// 2026-12-22, Samorost 1: an ATF of 8x8 whose first level is left out (png2atf -n): the second is taken,
			// and the texture stays 8x8 for the program. Version 3: lengths of 4 bytes, four formats a level
			var latf:Texture = context.createTexture(8, 8, Context3DTextureFormat.COMPRESSED, false);
			var lb:ByteArray = new ByteArray();
			lb.writeUTFBytes("ATF");
			lb.writeByte(0); lb.writeByte(0); lb.writeByte(0); lb.writeByte(255); lb.writeByte(3);
			lb.writeInt(44);
			lb.writeByte(3); lb.writeByte(3); lb.writeByte(3); lb.writeByte(2); // block compressed, 8x8, 2 levels
			for (var none:int = 0; none < 4 + 2; none++)
				lb.writeInt(0);
			lb.writeInt(8);
			lb.writeUnsignedInt(0xFF000000); lb.writeInt(0);
			lb.writeInt(0);
			latf.uploadCompressedTextureFromByteArray(lb, 0, false);
			context.setTextureAt(0, latf);
			context.clear(0, 0, 0, 1);
			context.drawTriangles(indices, 0, 2);
			context.drawToBitmapData(picture);
			var lGot:uint = picture.getPixel32(32, 32);
			trace("texture atf second level:", near(lGot, 255, 2, 2, 3) ? "ok" : "bad " + lGot.toString(16));

			// 2026-12-22, Samorost 1: an upload asked for as async says "textureReady", after the call and not in it; one
			// that is not async says nothing
			var ready:int = 0;
			var inCall:Boolean = true;
			latf.addEventListener("textureReady", function(e:Event):void { ready += inCall ? 100 : 1; });
			latf.uploadCompressedTextureFromByteArray(lb, 0, false);
			latf.uploadCompressedTextureFromByteArray(lb, 0, true);
			inCall = false;
			for (var from:int = getTimer(); getTimer() < from + 5;) {
			}
			new Stage(8, 8).enterFrame();
			new Stage(8, 8).enterFrame();
			trace("texture ready:", ready);

			// compressedAlpha ATF (format 5): ETC1 colour block + ETC1 alpha plane block
			var caatf:Texture = context.createTexture(4, 4, Context3DTextureFormat.COMPRESSED_ALPHA, false);
			var cacb:ByteArray = new ByteArray();
			cacb.writeByte(65); cacb.writeByte(84); cacb.writeByte(70); // "ATF"
			cacb.writeByte(0); cacb.writeByte(0); cacb.writeByte(27);  // old header
			cacb.writeByte(5); cacb.writeByte(2); cacb.writeByte(2); cacb.writeByte(1); // format 5, 4x4, 1 mip
			cacb.writeByte(0); cacb.writeByte(0); cacb.writeByte(0);   // DXT length 0
			cacb.writeByte(0); cacb.writeByte(0); cacb.writeByte(0);   // PVRTC length 0
			cacb.writeByte(0); cacb.writeByte(0); cacb.writeByte(16);  // ETC1 colour + alpha plane = 2 blocks
			cacb.writeByte(255); cacb.writeByte(0); cacb.writeByte(0); cacb.writeByte(0);
			cacb.writeByte(0); cacb.writeByte(0); cacb.writeByte(0); cacb.writeByte(0);
			cacb.writeByte(255); cacb.writeByte(0); cacb.writeByte(0); cacb.writeByte(0);
			cacb.writeByte(0); cacb.writeByte(0); cacb.writeByte(0); cacb.writeByte(0);
			caatf.uploadCompressedTextureFromByteArray(cacb, 0, false);
			context.setTextureAt(0, caatf);
			context.clear(0, 0, 0, 1);
			context.drawTriangles(indices, 0, 2);
			context.drawToBitmapData(picture);
			var caGot:uint = picture.getPixel32(32, 32);
			var caAlphaProg:Program3D = context.createProgram();
			caAlphaProg.upload(assembler.assemble("vertex", "m44 op, va0, vc0\nmov v0, va1"),
				assembler.assemble("fragment", "tex ft0, v0, fs0 <2d,clamp,nearest,mipnone>\nmov oc, ft0.wwww"));
			context.setProgram(caAlphaProg);
			context.clear(0, 0, 0, 1);
			context.drawTriangles(indices, 0, 2);
			context.drawToBitmapData(picture);
			var caAlphaGot:uint = picture.getPixel32(32, 32);
			context.setProgram(program);
			var caAlphaVal:int = (caAlphaGot >> 16) & 255;
			trace("texture atf compressedAlpha:", near(caGot, 255, 2, 2, 3) && Math.abs(caAlphaVal - 86) <= 2 ? "ok" : "bad " + caGot.toString(16) + "/" + caAlphaVal);

			// dynamic texture: re-uploading the same-size source reuses the texture bitmap
			var dynSrc:BitmapData = new BitmapData(8, 8, false, 0xFF0000FF);
			var dynTex:Texture = context.createTexture(8, 8, Context3DTextureFormat.BGRA, false);
			dynTex.uploadFromBitmapData(dynSrc, 0);
			context.setTextureAt(0, dynTex);
			context.clear(0, 0, 0, 1);
			context.drawTriangles(indices, 0, 2);
			context.drawToBitmapData(picture);
			var before:uint = picture.getPixel32(32, 32);
			for (var dy:int = 0; dy < 8; dy++) {
				for (var dx:int = 0; dx < 8; dx++) {
					dynSrc.setPixel32(dx, dy, 0xFFFF0000);
				}
			}
			dynTex.uploadFromBitmapData(dynSrc, 0);
			context.clear(0, 0, 0, 1);
			context.drawTriangles(indices, 0, 2);
			context.drawToBitmapData(picture);
			var after:uint = picture.getPixel32(32, 32);
			trace("texture dynamic update:", near(before, 0, 0, 255, 1) && near(after, 255, 0, 0, 1) ? "ok" : "bad");

			// two textures multiplied by the fragment shader (dual-texture TEV multiply plan)
			var mulA:BitmapData = new BitmapData(8, 8, false, 0xFFFF8040);
			var mulB:BitmapData = new BitmapData(8, 8, false, 0xFF80FF40);
			var texA:Texture = context.createTexture(8, 8, Context3DTextureFormat.BGRA, false);
			var texB:Texture = context.createTexture(8, 8, Context3DTextureFormat.BGRA, false);
			texA.uploadFromBitmapData(mulA, 0);
			texB.uploadFromBitmapData(mulB, 0);
			context.setTextureAt(0, texA);
			context.setTextureAt(1, texB);
			var mulProg:Program3D = context.createProgram();
			mulProg.upload(assembler.assemble("vertex", "m44 op, va0, vc0\nmov v0, va1"),
				assembler.assemble("fragment", "tex ft0, v0, fs0\ntex ft1, v0, fs1\nmul ft0, ft0, ft1\nmov oc, ft0"));
			context.setProgram(mulProg);
			context.clear(0, 0, 0, 1);
			context.drawTriangles(indices, 0, 2);
			context.drawToBitmapData(picture);
			var mulGot:uint = picture.getPixel32(32, 32);
			trace("texture mul2:", near(mulGot, 128, 128, 16, 2) ? "ok" : "bad " + mulGot.toString(16));
			context.setTextureAt(1, null);

			// alpha cutout with shader threshold: sub.w alpha, fc0.x ; kil ; add.w alpha, fc0.x
			var cutSrc:BitmapData = new BitmapData(8, 8, true, 0);
			for (var cy:int = 0; cy < 8; cy++) {
				for (var cx:int = 0; cx < 8; cx++) {
					cutSrc.setPixel32(cx, cy, 0x80FF8040);
				}
			}
			var cutTex:Texture = context.createTexture(8, 8, Context3DTextureFormat.BGRA, false);
			cutTex.uploadFromBitmapData(cutSrc, 0);
			context.setTextureAt(0, cutTex);
			var cutProg:Program3D = context.createProgram();
			cutProg.upload(assembler.assemble("vertex", "m44 op, va0, vc0\nmov v0, va1"),
				assembler.assemble("fragment", "tex ft0, v0, fs0\nsub ft0.w, ft0, fc0.xxxx\nkil ft0.xyzw\nadd ft0.w, ft0, fc0.xxxx\nmov oc, ft0"));
			context.setProgram(cutProg);
			context.setProgramConstantsFromVector(Context3DProgramType.FRAGMENT, 0, new <Number>[0.6, 0, 0, 0]);
			context.clear(0, 0, 0, 1);
			context.drawTriangles(indices, 0, 2);
			context.drawToBitmapData(picture);
			var cutOff:uint = picture.getPixel32(32, 32);
			context.setProgramConstantsFromVector(Context3DProgramType.FRAGMENT, 0, new <Number>[0.4, 0, 0, 0]);
			context.clear(0, 0, 0, 1);
			context.drawTriangles(indices, 0, 2);
			context.drawToBitmapData(picture);
			var cutOn:uint = picture.getPixel32(32, 32);
			trace("texture alpha cutout:", cutOff == 0xFF000000 && near(cutOn, 128, 64, 32, 1) ? "ok" : "bad " + cutOff.toString(16) + "/" + cutOn.toString(16));

			// Away3D SuperShader lighting shape: albedo * (ambient + diffuse) + specular
			var litSrc:BitmapData = new BitmapData(8, 8, false, 0xFFFF8040);
			var litTex:Texture = context.createTexture(8, 8, Context3DTextureFormat.BGRA, false);
			litTex.uploadFromBitmapData(litSrc, 0);
			context.setTextureAt(0, litTex);
			var litProg:Program3D = context.createProgram();
			litProg.upload(assembler.assemble("vertex", "m44 op, va0, vc0\nmov v0, va1"),
				assembler.assemble("fragment",
					"tex ft6, v0, fs0\nmov ft0, fc9\ndp3 ft3.x, fc2, ft0\nmul ft3, ft3.xxxx, fc3\nmov ft2, fc8\n" +
					"add ft2.xyz, ft3.xyz, ft2.xyz\nmul ft2.xyz, ft6.xyz, ft2.xyz\npow ft5.w, fc0.x, fc0.y\n" +
					"mul ft5.xyz, fc4.xyz, ft5.www\nadd ft2.xyz, ft2.xyz, ft5.xyz\nmov ft2.w, ft6.w\nmov oc, ft2"));
			context.setProgram(litProg);
			context.setProgramConstantsFromVector(Context3DProgramType.FRAGMENT, 0, new <Number>[
				0.5, 1, 0, 0,  0, 0, 0, 0,  1, 0, 0, 0,  0.5, 0.5, 0.5, 1,
				0.5, 0.5, 0.5, 1,  0, 0, 0, 0,  0, 0, 0, 0,  0, 0, 0, 0,
				0.25, 0.25, 0.25, 1,  1, 0, 0, 0]);
			context.clear(0, 0, 0, 1);
			context.drawTriangles(indices, 0, 2);
			context.drawToBitmapData(picture);
			var litGot:uint = picture.getPixel32(32, 32);
			trace("lit shader:", near(litGot, 255, 159, 112, 2) ? "ok" : "bad " + litGot.toString(16));

			// 15-tap separable blur (post-process style): averaging a linear ramp keeps it unchanged
			var blurSrc:BitmapData = new BitmapData(64, 64, false, 0);
			for (var bx:int = 0; bx < 64; bx++) {
				var bcol:uint = 0xFF000000 | ((bx * 4) << 16) | ((252 - bx * 4) << 8) | 128;
				for (var by:int = 0; by < 64; by++) {
					blurSrc.setPixel32(bx, by, bcol);
				}
			}
			var blurTex:Texture = context.createTexture(64, 64, Context3DTextureFormat.BGRA, false);
			blurTex.uploadFromBitmapData(blurSrc, 0);
			context.setTextureAt(0, blurTex);
			var bstep:Number = 1 / 64;
			var blurFrag:String = "mov ft0, v0\nsub ft0.x, v0, fc0.x\ntex ft1, ft0, fs0 <2d,clamp,linear,mipnone>\n";
			for (var bt:int = 1; bt < 15; bt++) {
				blurFrag += "add ft0.x, ft0, fc0.y\ntex ft2, ft0, fs0 <2d,clamp,linear,mipnone>\nadd ft1, ft1, ft2\n";
			}
			blurFrag += "mul oc, ft1, fc0.zzzz";
			var blurProg:Program3D = context.createProgram();
			blurProg.upload(assembler.assemble("vertex", "m44 op, va0, vc0\nmov v0, va1"),
				assembler.assemble("fragment", blurFrag));
			context.setProgram(blurProg);
			context.setProgramConstantsFromVector(Context3DProgramType.FRAGMENT, 0,
				new <Number>[7 * bstep, bstep, 1 / 15, 0]);
			context.clear(0, 0, 0, 1);
			context.drawTriangles(indices, 0, 2);
			context.drawToBitmapData(picture);
			var blurGot:uint = picture.getPixel32(32, 32);
			trace("multi-tap blur:", near(blurGot, 128, 124, 128, 3) ? "ok" : "bad " + blurGot.toString(16));
		}

		private static function stencil():void
		{
			context.configureBackBuffer(64, 64, 0, true);
			var program:Program3D = context.createProgram();
			program.upload(assembler.assemble("vertex", "mov op, va0"),
				assembler.assemble("fragment", "mov oc, fc0"));
			context.setProgram(program);
			var buffer:VertexBuffer3D = context.createVertexBuffer(3, 2);
			buffer.uploadFromVector(new <Number>[-1, -1, -1, 3, 3, -1], 0, 3);
			context.setVertexBufferAt(0, buffer, 0, Context3DVertexBufferFormat.FLOAT_2);
			var indices:IndexBuffer3D = context.createIndexBuffer(3);
			indices.uploadFromVector(new <uint>[0, 1, 2], 0, 3);
			context.setCulling(Context3DTriangleFace.NONE);
			context.setBlendFactors(Context3DBlendFactor.ONE, Context3DBlendFactor.ZERO);
			context.setDepthTest(true, Context3DCompareMode.ALWAYS);
			var picture:BitmapData = new BitmapData(64, 64, false, 0);
			var red:Vector.<Number> = new <Number>[1, 0, 0, 1];
			var blue:Vector.<Number> = new <Number>[0, 0, 1, 1];
			var green:Vector.<Number> = new <Number>[0, 1, 0, 1];

			// clear sets stencil to 7: EQUAL ref 7 passes, EQUAL ref 8 fails
			context.setStencilReferenceValue(7);
			context.setStencilActions(Context3DTriangleFace.FRONT_AND_BACK, Context3DCompareMode.EQUAL,
				Context3DStencilAction.KEEP, Context3DStencilAction.KEEP, Context3DStencilAction.KEEP);
			context.clear(0, 0, 0, 1, 1, 7);
			context.setProgramConstantsFromVector(Context3DProgramType.FRAGMENT, 0, red);
			context.drawTriangles(indices, 0, 1);
			context.drawToBitmapData(picture);
			var passHit:uint = picture.getPixel32(32, 32);
			trace("stencil equal pass:", near(passHit, 255, 0, 0, 1) ? "ok" : "bad " + passHit.toString(16));

			context.clear(0, 0, 0, 1, 1, 7);
			context.setStencilReferenceValue(8);
			context.setProgramConstantsFromVector(Context3DProgramType.FRAGMENT, 0, blue);
			context.drawTriangles(indices, 0, 1);
			context.drawToBitmapData(picture);
			var failHit:uint = picture.getPixel32(32, 32);
			trace("stencil equal fail:", failHit == 0xFF000000 ? "ok" : "bad " + failHit.toString(16));

			// ALWAYS + SET stores the reference; EQUAL 5 then passes
			context.setStencilReferenceValue(5);
			context.setStencilActions(Context3DTriangleFace.FRONT_AND_BACK, Context3DCompareMode.ALWAYS,
				Context3DStencilAction.SET, Context3DStencilAction.KEEP, Context3DStencilAction.KEEP);
			context.clear(0, 0, 0, 1, 1, 0);
			context.setProgramConstantsFromVector(Context3DProgramType.FRAGMENT, 0, red);
			context.drawTriangles(indices, 0, 1);
			context.setStencilActions(Context3DTriangleFace.FRONT_AND_BACK, Context3DCompareMode.EQUAL,
				Context3DStencilAction.KEEP, Context3DStencilAction.KEEP, Context3DStencilAction.KEEP);
			context.setStencilReferenceValue(5);
			context.setProgramConstantsFromVector(Context3DProgramType.FRAGMENT, 0, blue);
			context.drawTriangles(indices, 0, 1);
			context.drawToBitmapData(picture);
			var setHit:uint = picture.getPixel32(32, 32);
			trace("stencil set stores ref:", near(setHit, 0, 0, 255, 1) ? "ok" : "bad " + setHit.toString(16));

			context.setStencilReferenceValue(6);
			context.setProgramConstantsFromVector(Context3DProgramType.FRAGMENT, 0, green);
			context.drawTriangles(indices, 0, 1);
			context.drawToBitmapData(picture);
			var stale:uint = picture.getPixel32(32, 32);
			trace("stencil ref changed:", near(stale, 0, 0, 255, 1) ? "ok" : "bad " + stale.toString(16));

			// depth failure still runs actionOnDepthFail (SET 9); color-only clear keeps stencil 9
			context.setStencilReferenceValue(9);
			context.setStencilActions(Context3DTriangleFace.FRONT_AND_BACK, Context3DCompareMode.ALWAYS,
				Context3DStencilAction.KEEP, Context3DStencilAction.SET, Context3DStencilAction.KEEP);
			context.setDepthTest(true, Context3DCompareMode.NEVER);
			context.clear(0, 0, 0, 1, 1, 0);
			context.setProgramConstantsFromVector(Context3DProgramType.FRAGMENT, 0, red);
			context.drawTriangles(indices, 0, 1);
			context.setDepthTest(true, Context3DCompareMode.ALWAYS);
			context.clear(0, 0, 0, 1, 1, 0, 1); // color only
			context.setStencilActions(Context3DTriangleFace.FRONT_AND_BACK, Context3DCompareMode.EQUAL,
				Context3DStencilAction.KEEP, Context3DStencilAction.KEEP, Context3DStencilAction.KEEP);
			context.setProgramConstantsFromVector(Context3DProgramType.FRAGMENT, 0, blue);
			context.drawTriangles(indices, 0, 1);
			context.drawToBitmapData(picture);
			var dfailHit:uint = picture.getPixel32(32, 32);
			trace("stencil depth fail action:", near(dfailHit, 0, 0, 255, 1) ? "ok" : "bad " + dfailHit.toString(16));

			// write mask: SET 3 with writeMask 0x0F keeps the high nibble of the cleared 0xF0
			context.setStencilReferenceValue(3, 255, 15);
			context.setStencilActions(Context3DTriangleFace.FRONT_AND_BACK, Context3DCompareMode.ALWAYS,
				Context3DStencilAction.SET, Context3DStencilAction.KEEP, Context3DStencilAction.KEEP);
			context.clear(0, 0, 0, 1, 1, 0xF0);
			context.setProgramConstantsFromVector(Context3DProgramType.FRAGMENT, 0, red);
			context.drawTriangles(indices, 0, 1);
			context.setStencilActions(Context3DTriangleFace.FRONT_AND_BACK, Context3DCompareMode.EQUAL,
				Context3DStencilAction.KEEP, Context3DStencilAction.KEEP, Context3DStencilAction.KEEP);
			context.setStencilReferenceValue(0xF3);
			context.setProgramConstantsFromVector(Context3DProgramType.FRAGMENT, 0, blue);
			context.clear(0, 0, 0, 1, 1, 0, 1); // color only, keep stencil
			context.drawTriangles(indices, 0, 1);
			context.drawToBitmapData(picture);
			var maskHit:uint = picture.getPixel32(32, 32);
			trace("stencil write mask:", near(maskHit, 0, 0, 255, 1) ? "ok" : "bad " + maskHit.toString(16));
			context.setStencilReferenceValue(0);
			context.setStencilActions(Context3DTriangleFace.FRONT_AND_BACK, Context3DCompareMode.ALWAYS,
				Context3DStencilAction.KEEP, Context3DStencilAction.KEEP, Context3DStencilAction.KEEP);
			context.setDepthTest(true, Context3DCompareMode.LESS);
			context.configureBackBuffer(64, 64, 0, false); // back to the depth/stencil-less buffer of the other cases
		}

		private static function slots(stage:Stage):void
		{
			trace("stage3d slots:", stage.stage3Ds.length == 4 ? "ok" : "bad " + stage.stage3Ds.length);
			var slot1:Stage3D = stage.stage3Ds[1];
			var created:Boolean = false;
			slot1.addEventListener("context3DCreate", function(e:Event):void { created = true; });
			slot1.requestContext3D("baseline");
			new Stage(8, 8).enterFrame();
			var c1:Context3D = slot1.context3D;
			trace("slot1 context:", created && c1 != null && c1 != context ? "ok" : "bad");
			if (c1 == null) {
				return;
			}
			c1.configureBackBuffer(64, 64, 0, false);
			var program:Program3D = c1.createProgram();
			program.upload(assembler.assemble("vertex", "mov op, va0"),
				assembler.assemble("fragment", "mov oc, fc0"));
			c1.setProgram(program);
			var buffer:VertexBuffer3D = c1.createVertexBuffer(3, 2);
			buffer.uploadFromVector(new <Number>[-1, -1, -1, 3, 3, -1], 0, 3);
			c1.setVertexBufferAt(0, buffer, 0, Context3DVertexBufferFormat.FLOAT_2);
			var indices:IndexBuffer3D = c1.createIndexBuffer(3);
			indices.uploadFromVector(new <uint>[0, 1, 2], 0, 3);
			c1.setCulling(Context3DTriangleFace.NONE);
			c1.setBlendFactors(Context3DBlendFactor.ONE, Context3DBlendFactor.ZERO);
			c1.setProgramConstantsFromVector(Context3DProgramType.FRAGMENT, 0, new <Number>[0, 0, 1, 1]);
			c1.clear(0, 0, 0, 1);
			c1.drawTriangles(indices, 0, 1);
			var picture:BitmapData = new BitmapData(64, 64, false, 0);
			c1.drawToBitmapData(picture);
			var got:uint = picture.getPixel32(32, 32);
			trace("slot1 draw:", near(got, 0, 0, 255, 1) ? "ok" : "bad " + got.toString(16));
		}

		private static function unknownOpcode():void
		{
			var program:Program3D = context.createProgram();
			// an opcode that is not AGAL (the assembler made a good program, one byte spoiled):
			// logged once and skipped
			var fragment:ByteArray = assembler.assemble("fragment", "mov oc, v0");
			fragment[7] = 200; // the first instruction's opcode
			program.upload(assembler.assemble("vertex", "m44 op, va0, vc0"), fragment);
			context.setProgram(program);
			var buffer:VertexBuffer3D = context.createVertexBuffer(3, 6);
			buffer.uploadFromVector(new <Number>[
				8.5, 8.5, 1, 0, 0, 1,
				56.5, 8.5, 0, 1, 0, 1,
				32.5, 56.5, 0, 0, 1, 1], 0, 3);
			context.setVertexBufferAt(0, buffer, 0, Context3DVertexBufferFormat.FLOAT_2);
			context.setVertexBufferAt(1, buffer, 2, Context3DVertexBufferFormat.FLOAT_4);
			var indices:IndexBuffer3D = context.createIndexBuffer(3);
			indices.uploadFromVector(new <uint>[0, 1, 2], 0, 3);
			context.setProgramConstantsFromMatrix(Context3DProgramType.VERTEX, 0, orthographic(), true);
			context.setBlendFactors(Context3DBlendFactor.ONE, Context3DBlendFactor.ZERO);
			context.clear(0, 0, 0, 1);
			context.drawTriangles(indices, 0, 1);
			// the next draw with a good program must still be right
			var good:Program3D = context.createProgram();
			good.upload(assembler.assemble("vertex", "m44 op, va0, vc0\nmov v0, va1"),
				assembler.assemble("fragment", "mov oc, v0"));
			context.setProgram(good);
			context.drawTriangles(indices, 0, 1);
			var picture:BitmapData = new BitmapData(64, 64, false, 0);
			context.drawToBitmapData(picture);
			var centroid:uint = picture.getPixel32(32, 24);
			trace("unknown opcode:", near(centroid, 85, 85, 85, 1) ? "ok" : "bad " + centroid.toString(16));
		}
	}
}
