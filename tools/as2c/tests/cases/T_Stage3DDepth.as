package
{
	import com.adobe.utils.AGALMiniAssembler;
	import flash.display.BitmapData;
	import flash.display.Stage;
	import flash.display.Stage3D;
	import flash.display3D.Context3D;
	import flash.display3D.Context3DBlendFactor;
	import flash.display3D.Context3DClearMask;
	import flash.display3D.Context3DCompareMode;
	import flash.display3D.Context3DProgramType;
	import flash.display3D.Context3DTriangleFace;
	import flash.display3D.Context3DVertexBufferFormat;
	import flash.display3D.IndexBuffer3D;
	import flash.display3D.Program3D;
	import flash.display3D.VertexBuffer3D;
	import flash.geom.Matrix3D;

	// Tests Stage3D depth buffer, setDepthTest, clear masks, and setColorMask.
	public class T_Stage3DDepth
	{
		private static var context:Context3D;
		private static var program:Program3D;
		private static var indices:IndexBuffer3D;

		public static function run():void
		{
			var stage:Stage = new Stage(32, 32);
			var stage3D:Stage3D = stage.stage3Ds[0];
			stage3D.requestContext3D("baseline");
			stage.enterFrame();
			context = stage3D.context3D;
			context.configureBackBuffer(32, 32, 0, true);
			context.setCulling(Context3DTriangleFace.NONE);
			context.setBlendFactors(Context3DBlendFactor.ONE, Context3DBlendFactor.ZERO);

			var assembler:AGALMiniAssembler = new AGALMiniAssembler();
			program = context.createProgram();
			program.upload(assembler.assemble("vertex", "mov op, va0"),
				assembler.assemble("fragment", "mov oc, fc0"));
			context.setProgram(program);

			indices = context.createIndexBuffer(6);
			indices.uploadFromVector(new <uint>[0, 1, 2, 0, 2, 3], 0, 6);

			// 1. Default LESS depth test: near green (z=0.2) then far red (z=0.8) -> green wins
			context.setDepthTest(true, Context3DCompareMode.LESS);
			context.clear(0, 0, 0, 1, 1);
			drawQuad(0.2, 0, 1, 0);
			drawQuad(0.8, 1, 0, 0);
			var pic:BitmapData = new BitmapData(32, 32, false, 0);
			context.drawToBitmapData(pic);
			trace("depth less:", pic.getPixel32(16, 16) == 0xFF00FF00 ? "ok" : "bad " + pic.getPixel32(16, 16).toString(16));

			// 2. GREATER depth test: far blue (z=0.8) beats near green (z=0.2)
			context.setDepthTest(true, Context3DCompareMode.GREATER);
			drawQuad(0.8, 0, 0, 1);
			context.drawToBitmapData(pic);
			trace("depth greater:", pic.getPixel32(16, 16) == 0xFF0000FF ? "ok" : "bad " + pic.getPixel32(16, 16).toString(16));

			// 3. Clear DEPTH only: color stays blue, depth resets to 1.0, so red (z=0.9) draws with LESS
			context.clear(0, 0, 0, 1, 1, 0, Context3DClearMask.DEPTH);
			context.drawToBitmapData(pic);
			trace("clear depth keeps color:", pic.getPixel32(16, 16) == 0xFF0000FF ? "ok" : "bad " + pic.getPixel32(16, 16).toString(16));
			context.setDepthTest(true, Context3DCompareMode.LESS);
			drawQuad(0.9, 1, 0, 0);
			context.drawToBitmapData(pic);
			trace("after depth clear:", pic.getPixel32(16, 16) == 0xFFFF0000 ? "ok" : "bad " + pic.getPixel32(16, 16).toString(16));

			// 4. Clear COLOR only: resets color to black while keeping depth 0.9, so z=0.95 fails LESS
			context.clear(0, 0, 0, 1, 1, 0, Context3DClearMask.COLOR);
			drawQuad(0.95, 1, 1, 0);
			context.drawToBitmapData(pic);
			trace("clear color keeps depth:", pic.getPixel32(16, 16) == 0xFF000000 ? "ok" : "bad " + pic.getPixel32(16, 16).toString(16));

			// 5. Color mask: write green only onto black
			context.clear(0, 0, 0, 1, 1);
			context.setColorMask(false, true, false, true);
			drawQuad(0.5, 1, 1, 1);
			context.drawToBitmapData(pic);
			trace("color mask:", pic.getPixel32(16, 16) == 0xFF00FF00 ? "ok" : "bad " + pic.getPixel32(16, 16).toString(16));

			// 6. Depth-only write (colorMask all false) blocks subsequent farther quad
			context.setColorMask(false, false, false, false);
			drawQuad(0.2, 1, 1, 1);
			context.setColorMask(true, true, true, true);
			drawQuad(0.4, 1, 0, 0);
			context.drawToBitmapData(pic);
			trace("depth only write:", pic.getPixel32(16, 16) == 0xFF00FF00 ? "ok" : "bad " + pic.getPixel32(16, 16).toString(16));

			// 7. depthMask=false does not update depth buffer
			context.clear(0, 0, 0, 1, 1);
			context.setDepthTest(false, Context3DCompareMode.LESS);
			drawQuad(0.2, 0, 1, 0);
			context.setDepthTest(true, Context3DCompareMode.LESS);
			drawQuad(0.5, 1, 0, 0);
			context.drawToBitmapData(pic);
			trace("depth mask false:", pic.getPixel32(16, 16) == 0xFFFF0000 ? "ok" : "bad " + pic.getPixel32(16, 16).toString(16));
		}

		private static function drawQuad(z:Number, r:Number, g:Number, b:Number):void
		{
			var vb:VertexBuffer3D = context.createVertexBuffer(4, 3);
			vb.uploadFromVector(new <Number>[
				-1, -1, z,
				1, -1, z,
				1, 1, z,
				-1, 1, z], 0, 4);
			context.setVertexBufferAt(0, vb, 0, Context3DVertexBufferFormat.FLOAT_3);
			context.setProgramConstantsFromVector(Context3DProgramType.FRAGMENT, 0, new <Number>[r, g, b, 1]);
			context.drawTriangles(indices, 0, 2);
		}
	}
}
