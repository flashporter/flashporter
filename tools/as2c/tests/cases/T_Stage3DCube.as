package
{
	import com.adobe.utils.AGALMiniAssembler;
	import flash.display.BitmapData;
	import flash.display.Stage;
	import flash.display.Stage3D;
	import flash.display3D.Context3D;
	import flash.display3D.Context3DBlendFactor;
	import flash.display3D.Context3DProgramType;
	import flash.display3D.Context3DTextureFormat;
	import flash.display3D.Context3DTriangleFace;
	import flash.display3D.Context3DVertexBufferFormat;
	import flash.display3D.IndexBuffer3D;
	import flash.display3D.Program3D;
	import flash.display3D.VertexBuffer3D;
	import flash.display3D.textures.CubeTexture;
	import flash.events.Event;

	// Tests CubeTexture 6-face sampling, Event.CONTEXT3D_CREATE, and driverInfo after dispose.
	public class T_Stage3DCube
	{
		public static function run():void
		{
			var stage:Stage = new Stage(16, 16);
			var s3d:Stage3D = stage.stage3Ds[0];
			var gotEvent:Boolean = false;
			s3d.addEventListener(Event.CONTEXT3D_CREATE, function(e:Event):void { gotEvent = true; });
			s3d.requestContext3D("baseline");
			stage.enterFrame();
			trace("context3DCreate:", gotEvent);
			var ctx:Context3D = s3d.context3D;
			ctx.configureBackBuffer(16, 16, 0, false);
			ctx.setCulling(Context3DTriangleFace.NONE);
			ctx.setBlendFactors(Context3DBlendFactor.ONE, Context3DBlendFactor.ZERO);

			var colors:Array = [0xFFFF0000, 0xFF00FF00, 0xFF0000FF, 0xFFFFFF00, 0xFFFF00FF, 0xFF00FFFF];
			var names:Array = ["+X", "-X", "+Y", "-Y", "+Z", "-Z"];
			var dirs:Array = [
				[1, 0, 0], [-1, 0, 0], [0, 1, 0], [0, -1, 0], [0, 0, 1], [0, 0, -1]
			];
			var cube:CubeTexture = ctx.createCubeTexture(2, Context3DTextureFormat.BGRA, false);
			for (var f:int = 0; f < 6; f++) {
				cube.uploadFromBitmapData(new BitmapData(2, 2, false, colors[f]), uint(f), 0);
			}
			var assembler:AGALMiniAssembler = new AGALMiniAssembler();
			var prog:Program3D = ctx.createProgram();
			prog.upload(assembler.assemble("vertex", "mov op, va0"),
				assembler.assemble("fragment", "tex oc, fc0, fs0 <cube,clamp,nearest,mipnone>"));
			ctx.setProgram(prog);
			ctx.setTextureAt(0, cube);
			var vb:VertexBuffer3D = ctx.createVertexBuffer(3, 2);
			vb.uploadFromVector(new <Number>[-1, -1, -1, 3, 3, -1], 0, 3);
			ctx.setVertexBufferAt(0, vb, 0, Context3DVertexBufferFormat.FLOAT_2);
			var ib:IndexBuffer3D = ctx.createIndexBuffer(3);
			ib.uploadFromVector(new <uint>[0, 1, 2], 0, 3);

			var pic:BitmapData = new BitmapData(16, 16, false, 0);
			for (var i:int = 0; i < 6; i++) {
				ctx.setProgramConstantsFromVector(Context3DProgramType.FRAGMENT, 0,
					new <Number>[dirs[i][0], dirs[i][1], dirs[i][2], 0]);
				ctx.clear(0, 0, 0, 1);
				ctx.drawTriangles(ib, 0, 1);
				ctx.drawToBitmapData(pic);
				var got:uint = pic.getPixel32(8, 8);
				trace("cube " + names[i] + ":", got == uint(colors[i]) ? "ok" : "bad " + got.toString(16));
			}

			var before:String = ctx.driverInfo;
			ctx.dispose();
			trace("disposed info:", before != "Disposed" && ctx.driverInfo == "Disposed");
		}
	}
}
