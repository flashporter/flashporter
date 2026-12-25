// `kil` takes one of four pixels away, the others then read a linear texture: the one that is gone lies half a texel outside it, and was
// read 64 MB behind the picture (Away3D's Monster Head Shading ended on the PC, 2026-12-25).
package {
	import com.adobe.utils.AGALMiniAssembler;
	import flash.display.BitmapData;
	import flash.display3D.Context3D;
	import flash.display3D.IndexBuffer3D;
	import flash.display3D.Program3D;
	import flash.display3D.VertexBuffer3D;
	import flash.display3D.textures.Texture;

	public class T_Stage3DKilled {
		public static function run():void {
			var c:Context3D = new Context3D();
			c.configureBackBuffer(16, 4, 0, false);
			var v:VertexBuffer3D = c.createVertexBuffer(4, 5);
			v.uploadFromVector(Vector.<Number>([-1, -1, 0, 0, 1, 1, -1, 0, 1, 1, -1, 1, 0, 0, 0, 1, 1, 0, 1, 0]), 0, 4);
			var indices:IndexBuffer3D = c.createIndexBuffer(6);
			indices.uploadFromVector(Vector.<uint>([0, 1, 2, 2, 1, 3]), 0, 6);
			c.setVertexBufferAt(0, v, 0, "float3");
			c.setVertexBufferAt(1, v, 3, "float2");
			c.setCulling("none");
			var t:Texture = c.createTexture(8, 8, "bgra", false);
			t.uploadFromBitmapData(new BitmapData(8, 8, false, 0x3366CC));
			c.setTextureAt(0, t);
			c.setProgramConstantsFromVector("fragment", 0, Vector.<Number>([0.06, 0, 0, 0]));
			for each (var wrap:String in ["clamp", "repeat"]) {
				for each (var filter:String in ["linear", "nearest"]) {
					var a:AGALMiniAssembler = new AGALMiniAssembler();
					var p:Program3D = c.createProgram();
					p.upload(a.assemble("vertex", "mov op, va0\nmov v0, va1"),
						a.assemble("fragment", "sub ft1, v0, fc0\nkil ft1.x\ntex ft0, v0, fs0 <2d," + wrap + "," + filter + ",mipnone>\nmov oc, ft0"));
					c.setProgram(p);
					c.clear(1, 0, 0, 1);
					c.drawTriangles(indices);
					var out:BitmapData = new BitmapData(16, 4, false, 0);
					c.drawToBitmapData(out);
					trace(wrap, filter, out.getPixel(0, 1).toString(16), out.getPixel(1, 1).toString(16), out.getPixel(3, 1).toString(16), out.getPixel(15, 1).toString(16));
				}
			}
		}
	}
}
