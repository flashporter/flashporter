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
	import flash.display3D.textures.Texture;
	import flash.events.Event;
	import flash.geom.Matrix3D;
	import flash.utils.ByteArray;

	// Stage3D software reference (flash/stage3d_render.c) running real AGAL bytecode from
	// AGALMiniAssembler. One coloured triangle (m44 / mov), a 2x2 textured quad (tex, nearest and
	// linear), every arithmetic / matrix / compare opcode (rcp sqt rsq log exp nrm sin cos sgn seq
	// sne crs too), the if / els / eif branches (AGAL v2), and an unknown opcode that must be
	// skipped without breaking the next draw.
	public class T_Stage3D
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
			context = stage3D.context3D;
			trace("context:", created, context != null, stage3D.visible);
			context.configureBackBuffer(64, 64, 0, false);
			context.setCulling(Context3DTriangleFace.NONE);
			assembler = new AGALMiniAssembler();
			triangle();
			textured(false);
			textured(true);
			opcodes();
			branches();
			derivatives();
			unknownOpcode();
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

		private static function triangle():void
		{
			var program:Program3D = context.createProgram();
			program.upload(assembler.assemble("vertex", "m44 op, va0, vc0\nmov v0, va1"),
				assembler.assemble("fragment", "mov oc, v0"));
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
			var picture:BitmapData = new BitmapData(64, 64, false, 0);
			context.drawToBitmapData(picture);
			// the centroid is the center of pixel (32, 24): a third of each colour
			var centroid:uint = picture.getPixel32(32, 24);
			var corner:uint = picture.getPixel32(2, 2);
			trace("triangle centroid:", near(centroid, 85, 85, 85, 1) ? "ok" : "bad " + centroid.toString(16));
			trace("triangle corner:", corner == 0xFF000000 ? "ok" : "bad " + corner.toString(16));

			// the same triangle in half-transparent white over black: source alpha blending
			context.setBlendFactors(Context3DBlendFactor.SOURCE_ALPHA, Context3DBlendFactor.ONE_MINUS_SOURCE_ALPHA);
			buffer.uploadFromVector(new <Number>[
				8.5, 8.5, 1, 1, 1, 0.5,
				56.5, 8.5, 1, 1, 1, 0.5,
				32.5, 56.5, 1, 1, 1, 0.5], 0, 3);
			context.clear(0, 0, 0, 1);
			context.drawTriangles(indices, 0, 1);
			context.drawToBitmapData(picture);
			var blended:uint = picture.getPixel32(32, 24);
			trace("triangle blended:", near(blended, 128, 128, 128, 1) ? "ok" : "bad " + blended.toString(16));

			// present hands the picture to the stage (the platform composites it behind the display
			// list); the back buffer keeps it, so the read-back is unchanged
			context.present();
			context.drawToBitmapData(picture);
			var afterPresent:uint = picture.getPixel32(32, 24);
			trace("present:", near(afterPresent, 128, 128, 128, 1) ? "ok" : "bad " + afterPresent.toString(16));
		}

		private static function textured(linear:Boolean):void
		{
			var tile:BitmapData = new BitmapData(2, 2, true, 0);
			tile.setPixel32(0, 0, 0xFFFF0000);
			tile.setPixel32(1, 0, 0xFF00FF00);
			tile.setPixel32(0, 1, 0xFF0000FF);
			tile.setPixel32(1, 1, 0xFFFFFFFF);
			var texture:Texture = context.createTexture(2, 2, Context3DTextureFormat.BGRA, false);
			texture.uploadFromBitmapData(tile);
			var program:Program3D = context.createProgram();
			program.upload(assembler.assemble("vertex", "m44 op, va0, vc0\nmov v0, va1"),
				assembler.assemble("fragment", "tex oc, v0, fs0 <2d,clamp," + (linear ? "linear" : "nearest") + ",mipnone>"));
			context.setProgram(program);
			context.setTextureAt(0, texture);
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
			context.clear(0, 0, 0, 1);
			context.drawTriangles(indices, 0, 2);
			var picture:BitmapData = new BitmapData(64, 64, false, 0);
			context.drawToBitmapData(picture);
			if (linear) {
				// the pixel center (32, 32) is u = 32.5 / 64: the bilinear mix of the 2x2 tile there
				var middle:uint = picture.getPixel32(32, 32);
				var f:Number = (32.5 / 64) * 2 - 0.5;
				var wantR:int = Math.round(((1 - f) * (1 - f) + f * f) * 255);
				var wantG:int = Math.round(f * 255);
				var wantB:int = Math.round(f * 255);
				trace("texture midpoint:", near(middle, wantR, wantG, wantB, 1) ? "ok" : "bad " + middle.toString(16));
				return;
			}
			var texels:Boolean = picture.getPixel32(16, 16) == 0xFFFF0000 && picture.getPixel32(48, 16) == 0xFF00FF00 &&
				picture.getPixel32(16, 48) == 0xFF0000FF && picture.getPixel32(48, 48) == 0xFFFFFFFF;
			trace("texture texels:", texels ? "ok" : "bad");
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

		// the second AGAL slice: the arithmetic, dot product, matrix and compare opcodes
		private static function opcodes():void
		{
			var dot:Vector.<Number> = new <Number>[0.5, 0.25, 0.125, 0.0625, 1, 1, 1, 1];
			check("dp3", "dp3 ft0, fc0, fc1\nmov oc, ft0", dot, 223, 223, 223);
			check("dp4", "dp4 ft0, fc0, fc1\nmov oc, ft0", dot, 239, 239, 239);
			check("abs", "abs ft0, fc0\nmov oc, ft0", new <Number>[-0.5, 0.25, -1, 0.75], 128, 64, 255);
			check("neg", "neg ft0, fc0\nmov oc, ft0", new <Number>[-0.5, -0.25, -1, 0.5], 128, 64, 255);
			check("sat", "sat ft0, fc0\nmov oc, ft0", new <Number>[-1, 0.5, 2, 0.25], 0, 128, 255);
			// the matrix rows are fc0..fc2, the vector fc3
			check("m33", "m33 ft0, fc3, fc0\nmov oc, ft0",
				new <Number>[0.5, 0.5, 0, 0, 0, 0.5, 0.5, 0, 0.5, 0, 0.5, 0, 0.5, 0.25, 0.125, 1], 96, 48, 80);
			check("m34", "m34 ft0, fc3, fc0\nmov oc, ft0",
				new <Number>[1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 1, 0.5, 0.25, 0.125, 0.0625], 128, 64, 48);
			check("pow", "pow ft0, fc0, fc1\nmov oc, ft0", new <Number>[0.5, 0.25, 4, 1, 2, 0.5, -1, 1], 64, 128, 64);
			check("slt", "slt ft0, fc0, fc1\nmov oc, ft0",
				new <Number>[0.25, 0.75, 0.5, 0.5, 0.5, 0.5, 0.5, 0.25], 255, 0, 0);
			check("sge", "sge ft0, fc0, fc1\nmov oc, ft0",
				new <Number>[0.25, 0.75, 0.5, 0.5, 0.5, 0.5, 0.5, 0.25], 0, 255, 255);
			check("rcp", "rcp ft0, fc0\nmov oc, ft0", new <Number>[2, 4, 8, 1], 128, 64, 32);
			check("sqt", "sqt ft0, fc0\nmov oc, ft0", new <Number>[0.25, 0.5, 1, 0.75], 128, 180, 255);
			check("rsq", "rsq ft0, fc0\nmov oc, ft0", new <Number>[4, 2, 1, 1], 128, 180, 255);
			check("log", "log ft0, fc0\nmov oc, ft0", new <Number>[2, 1.5, 1.25, 1], 255, 149, 82);
			check("exp", "exp ft0, fc0\nmov oc, ft0", new <Number>[-1, -2, -3, 0], 128, 64, 32);
			check("nrm", "nrm ft0, fc0\nmov oc, ft0", new <Number>[3, 0, 4, 1], 153, 0, 204);
			check("sin", "sin ft0, fc0\nmov oc, ft0", new <Number>[0, Math.PI / 2, Math.PI, 0], 0, 255, 0);
			check("cos", "cos ft0, fc0\nmov oc, ft0", new <Number>[0, Math.PI / 2, Math.PI, 0], 255, 0, 0);
			check("sgn", "sgn ft0, fc0\nmov oc, ft0", new <Number>[-5, 0, 2.5, 0], 0, 0, 255);
			check("seq", "seq ft0, fc0, fc1\nmov oc, ft0", new <Number>[1, 2, 3, 4, 1, 0, 3, 5], 255, 0, 255);
			check("sne", "sne ft0, fc0, fc1\nmov oc, ft0", new <Number>[1, 2, 3, 4, 1, 0, 3, 5], 0, 255, 0);
			check("crs", "crs ft0, fc0, fc1\nmov oc, ft0", new <Number>[1, 0, 0, 0, 0, 1, 0, 0], 0, 0, 255);
		}

		// the if / els / eif opcodes: the then block when the condition holds, else the else block
		private static function branches():void
		{
			check("ife taken", "ife fc0, fc1\nmov ft0, fc2\nels\nmov ft0, fc3\neif\nmov oc, ft0",
				new <Number>[1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 1, 0, 1, 0, 1], 255, 0, 0, 2);
			check("ife not taken", "ife fc0, fc1\nmov ft0, fc2\nels\nmov ft0, fc3\neif\nmov oc, ft0",
				new <Number>[1, 1, 1, 1, 2, 1, 1, 1, 1, 0, 0, 1, 0, 1, 0, 1], 0, 255, 0, 2);
			check("ine taken", "ine fc0, fc1\nmov ft0, fc2\nels\nmov ft0, fc3\neif\nmov oc, ft0",
				new <Number>[1, 1, 1, 1, 2, 1, 1, 1, 1, 0, 0, 1, 0, 1, 0, 1], 255, 0, 0, 2);
			check("ifg taken", "ifg fc0, fc1\nmov ft0, fc2\nels\nmov ft0, fc3\neif\nmov oc, ft0",
				new <Number>[2, 2, 2, 2, 1, 1, 1, 1, 1, 0, 0, 1, 0, 1, 0, 1], 255, 0, 0, 2);
			check("ifg not taken", "ifg fc0, fc1\nmov ft0, fc2\nels\nmov ft0, fc3\neif\nmov oc, ft0",
				new <Number>[1, 2, 1, 1, 1, 2, 1, 1, 1, 0, 0, 1, 0, 1, 0, 1], 0, 255, 0, 2);
			check("ifl taken", "ifl fc0, fc1\nmov ft0, fc2\nels\nmov ft0, fc3\neif\nmov oc, ft0",
				new <Number>[1, 1, 1, 1, 2, 2, 2, 2, 1, 0, 0, 1, 0, 1, 0, 1], 255, 0, 0, 2);
			// no els: a failed condition skips the block (ft0 keeps what it had)
			check("if without els", "mov ft0, fc2\nife fc0, fc1\nmov ft0, fc3\neif\nmov oc, ft0",
				new <Number>[1, 1, 1, 1, 2, 1, 1, 1, 0, 1, 0, 1], 0, 255, 0, 2);
		}

		// ddx / ddy: the screen-space derivative of a varying, the difference to the pixel's
		// quad neighbours (v0 = the clip position: 1/32 a pixel in x, -1/32 in y)
		private static function derivatives():void
		{
			var buffer:VertexBuffer3D = context.createVertexBuffer(3, 2);
			buffer.uploadFromVector(new <Number>[-1, -1, -1, 3, 3, -1], 0, 3);
			context.setVertexBufferAt(0, buffer, 0, Context3DVertexBufferFormat.FLOAT_2);
			var indices:IndexBuffer3D = context.createIndexBuffer(3);
			indices.uploadFromVector(new <uint>[0, 1, 2], 0, 3);
			context.setCulling(Context3DTriangleFace.NONE);
			context.setBlendFactors(Context3DBlendFactor.ONE, Context3DBlendFactor.ZERO);

			var program:Program3D = context.createProgram();
			program.upload(assembler.assemble("vertex", "mov op, va0\nmov v0, va0"),
				assembler.assemble("fragment",
					"mov ft0, v0\nddx ft1, ft0\nddy ft2, ft0\nmul ft1, ft1, fc0\nmul ft2, ft2, fc1\nadd ft3, ft1, ft2\nmov oc, ft3", 2));
			context.setProgram(program);
			context.setProgramConstantsFromVector(Context3DProgramType.FRAGMENT, 0,
				new <Number>[8, 8, 8, 0, 8, -8, 8, 0]);
			context.clear(0, 0, 0, 1);
			context.drawTriangles(indices, 0, 1);
			var picture:BitmapData = new BitmapData(64, 64, false, 0);
			context.drawToBitmapData(picture);
			var got:uint = picture.getPixel32(32, 32);
			trace("ddx/ddy:", near(got, 64, 64, 0, 1) ? "ok" : "bad " + got.toString(16));

			// a constant has no derivative
			program.upload(assembler.assemble("vertex", "mov op, va0"),
				assembler.assemble("fragment", "mov ft0, fc0\nddx ft1, ft0\nmov oc, ft1", 2));
			context.setProgram(program);
			context.setProgramConstantsFromVector(Context3DProgramType.FRAGMENT, 0, new <Number>[0.5, 0.5, 0.5, 1]);
			context.clear(0, 0, 0, 1);
			context.drawTriangles(indices, 0, 1);
			picture = new BitmapData(64, 64, false, 0);
			context.drawToBitmapData(picture);
			var flat:uint = picture.getPixel32(32, 32);
			trace("ddx of a constant:", near(flat, 0, 0, 0, 0) ? "ok" : "bad " + flat.toString(16));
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
