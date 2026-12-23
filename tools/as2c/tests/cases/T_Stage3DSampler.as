// Context3D.setSamplerStateAt, createRectangleTexture, setProgramConstantsFromByteArray, the back buffer's size and the classes of
// constants (2026-12-23): they were missing.
package {
	import com.adobe.utils.AGALMiniAssembler;
	import flash.display.BitmapData;
	import flash.display3D.Context3D;
	import flash.display3D.Context3DBufferUsage;
	import flash.display3D.Context3DFillMode;
	import flash.display3D.Context3DMipFilter;
	import flash.display3D.Context3DProfile;
	import flash.display3D.Context3DProgramType;
	import flash.display3D.Context3DTextureFilter;
	import flash.display3D.Context3DWrapMode;
	import flash.display3D.IndexBuffer3D;
	import flash.display3D.Program3D;
	import flash.display3D.VertexBuffer3D;
	import flash.display3D.textures.RectangleTexture;
	import flash.utils.ByteArray;
	import flash.utils.Endian;

	public class T_Stage3DSampler {
		private static var c:Context3D = new Context3D();
		private static var indices:IndexBuffer3D;

		private static function program(sampler:String):Program3D {
			var a:AGALMiniAssembler = new AGALMiniAssembler();
			var p:Program3D = c.createProgram();
			p.upload(a.assemble("vertex", "mov op, va0\nmov v0, va1"), a.assemble("fragment", "tex ft0, v0, fs0 <2d," + sampler + ">\nmul oc, ft0, fc0"));
			return p;
		}

		// the pixel at three places across the target; the texture goes twice across it (u 0 to 2)
		private static function draw():String {
			c.clear(0, 0, 0, 1);
			c.drawTriangles(indices);
			var out:BitmapData = new BitmapData(16, 4, false, 0);
			c.drawToBitmapData(out);
			return [1, 6, 9, 14].map(function(x:int, i:int, all:Array):String { return out.getPixel(x, 2).toString(16); }).join(" ");
		}

		public static function run():void {
			c.configureBackBuffer(16, 4, 0, false);
			trace(c.backBufferWidth, c.backBufferHeight, c.maxBackBufferWidth, c.profile == Context3DProfile.BASELINE, Context3D.supportsVideoTexture);
			var v:VertexBuffer3D = c.createVertexBuffer(4, 5, Context3DBufferUsage.STATIC_DRAW);
			v.uploadFromVector(Vector.<Number>([-1, -1, 0, 0, 1, 1, -1, 0, 2, 1, -1, 1, 0, 0, 0, 1, 1, 0, 2, 0]), 0, 4);
			indices = c.createIndexBuffer(6);
			indices.uploadFromVector(Vector.<uint>([0, 1, 2, 2, 1, 3]), 0, 6);
			c.setVertexBufferAt(0, v, 0, "float3");
			c.setVertexBufferAt(1, v, 3, "float2");
			var white:ByteArray = new ByteArray();
			white.endian = Endian.LITTLE_ENDIAN;
			white.writeUnsignedInt(0); // (the registers begin after it)
			for (var i:int = 0; i < 4; i++)
				white.writeFloat(1);
			white.endian = Endian.BIG_ENDIAN;
			white.position = 3;
			c.setProgramConstantsFromByteArray(Context3DProgramType.FRAGMENT, 0, 1, white, 4);
			trace(white.position, white.endian);

			var picture:BitmapData = new BitmapData(2, 1, false, 0xFF0000);
			picture.setPixel(1, 0, 0x0000FF);
			var t:RectangleTexture = c.createRectangleTexture(2, 1, "bgra", false);
			t.uploadFromBitmapData(picture);
			c.setTextureAt(0, t);
			c.setCulling("none");

			var clamp:Program3D = program("clamp,nearest,mipnone"), ignore:Program3D = program("clamp,nearest,mipnone,ignoresampler");
			c.setProgram(clamp);
			trace("clamp ", draw());
			c.setSamplerStateAt(0, Context3DWrapMode.REPEAT, Context3DTextureFilter.NEAREST, Context3DMipFilter.MIPNONE);
			trace("repeat", draw());
			c.setProgram(clamp);
			trace("its own again", draw());
			c.setProgram(ignore);
			trace("ignoresampler", draw());
			c.setSamplerStateAt(0, Context3DWrapMode.CLAMP, Context3DTextureFilter.NEAREST, Context3DMipFilter.MIPNONE);
			trace("clamp ", draw());
			for each (var wrong:Array in [[0, "mirror", "nearest", "mipnone"], [9, "clamp", "nearest", "mipnone"]]) {
				try {
					c.setSamplerStateAt(wrong[0], wrong[1], wrong[2], wrong[3]);
				} catch (e:Error) {
					trace(e.errorID);
				}
			}
			trace(Context3DFillMode.WIREFRAME, Context3DTextureFilter.ANISOTROPIC16X, Context3DWrapMode.CLAMP_U_REPEAT_V);
		}
	}
}
