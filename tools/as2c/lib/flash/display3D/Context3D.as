// flash.display3D.Context3D written in AS3 (tools/as2c/lib): the context state (back buffer,
// constants, buffers, program, textures, blend / cull / scissor) of a Stage3D. The AGAL
// interpreter and the rasterizer are C (flash/stage3d_render.c, called through Stage3DRender).
package flash.display3D
{
	import flash.display.BitmapData;
	import flash.display.Stage3D;
	import flash.display3D.textures.Texture;
	import flash.events.EventDispatcher;
	import flash.geom.Matrix3D;
	import flash.geom.Point;
	import flash.geom.Rectangle;

	public class Context3D extends EventDispatcher
	{
		public var enableErrorChecking:Boolean = false;
		private var stage3D:Stage3D; // where present puts the picture
		private var backBuffer:BitmapData;
		private var renderTarget:BitmapData;
		private var currentProgram:Program3D;
		private var vertexConstants:Vector.<Number> = new Vector.<Number>(128 * 4);
		private var fragmentConstants:Vector.<Number> = new Vector.<Number>(64 * 4);
		private var attributeBuffers:Array = [];
		private var attributeOffsets:Array = [];
		private var attributeFormats:Array = [];
		private var textures:Array = [];
		private var blendSource:int = 1; // ONE
		private var blendDestination:int = 0; // ZERO
		private var cullFace:int = 2; // BACK, as Flash's default
		private var scissor:Rectangle;

		public function Context3D(owner:Stage3D = null)
		{
			super();
			stage3D = owner;
		}

		public function configureBackBuffer(width:int, height:int, antiAlias:int, enableDepthAndStencil:Boolean,
			preserveDrawingBuffer:Boolean = false):void
		{
			backBuffer = new BitmapData(width, height, false, 0xFF000000);
			renderTarget = null;
		}

		public function clear(red:Number = 0, green:Number = 0, blue:Number = 0, alpha:Number = 1,
			depth:Number = 1, stencil:uint = 0, mask:uint = 0xFFFFFFFF):void
		{
			Stage3DRender.clear(target(), red, green, blue, alpha);
		}

		// ADAPTATION: the software reference draws into the bitmap that is the picture; Flash swaps
		// the buffers here. The platform composites this bitmap into the stage picture, behind the
		// display list, at the Stage3D's place.
		public function present():void
		{
			Stage3DRender.present(backBuffer, stage3D != null ? stage3D.x : 0, stage3D.y);
		}

		public function createProgram():Program3D
		{
			return new Program3D();
		}

		public function createVertexBuffer(numVertices:int, data32PerVertex:int, bufferUsage:String = "staticDraw"):VertexBuffer3D
		{
			return new VertexBuffer3D(numVertices, data32PerVertex);
		}

		public function createIndexBuffer(numIndices:int, bufferUsage:String = "staticDraw"):IndexBuffer3D
		{
			return new IndexBuffer3D(numIndices);
		}

		public function createTexture(width:int, height:int, format:String, optimizeForRenderToTexture:Boolean,
			streamingLevels:int = 0):Texture
		{
			return new Texture(width, height, format);
		}

		public function setProgram(program:Program3D):void
		{
			currentProgram = program;
		}

		public function setProgramConstantsFromVector(programType:String, firstRegister:int, data:Vector.<Number>,
			numRegisters:int = -1):void
		{
			var registers:int = numRegisters < 0 ? int(data.length / 4) : numRegisters;
			var constants:Vector.<Number> = programType == Context3DProgramType.VERTEX ? vertexConstants : fragmentConstants;
			for (var i:int = 0; i < registers * 4; i++) {
				if (firstRegister * 4 + i < constants.length && i < data.length) {
					constants[firstRegister * 4 + i] = data[i];
				}
			}
		}

		public function setProgramConstantsFromMatrix(programType:String, firstRegister:int, matrix:Matrix3D,
			transposedMatrix:Boolean = false):void
		{
			var constants:Vector.<Number> = programType == Context3DProgramType.VERTEX ? vertexConstants : fragmentConstants;
			var data:Vector.<Number> = matrix.rawData;
			for (var i:int = 0; i < 16; i++) {
				var j:int = transposedMatrix ? (i % 4) * 4 + int(i / 4) : i;
				if (firstRegister * 4 + i < constants.length) {
					constants[firstRegister * 4 + i] = data[j];
				}
			}
		}

		public function setVertexBufferAt(index:int, buffer:VertexBuffer3D, bufferOffset:int = 0,
			format:String = "float4"):void
		{
			attributeBuffers[index] = buffer;
			attributeOffsets[index] = bufferOffset;
			attributeFormats[index] = format == Context3DVertexBufferFormat.FLOAT_1 ? 1 :
				format == Context3DVertexBufferFormat.FLOAT_2 ? 2 :
				format == Context3DVertexBufferFormat.FLOAT_3 ? 3 : 4;
		}

		public function setTextureAt(sampler:int, texture:Texture):void
		{
			textures[sampler] = texture;
		}

		public function setBlendFactors(sourceFactor:String, destinationFactor:String):void
		{
			blendSource = blendNumber(sourceFactor);
			blendDestination = blendNumber(destinationFactor);
		}

		private static function blendNumber(factor:String):int
		{
			switch (factor) {
			case Context3DBlendFactor.ZERO: return 0;
			case Context3DBlendFactor.SOURCE_COLOR: return 2;
			case Context3DBlendFactor.ONE_MINUS_SOURCE_COLOR: return 3;
			case Context3DBlendFactor.SOURCE_ALPHA: return 4;
			case Context3DBlendFactor.ONE_MINUS_SOURCE_ALPHA: return 5;
			case Context3DBlendFactor.DESTINATION_ALPHA: return 6;
			case Context3DBlendFactor.ONE_MINUS_DESTINATION_ALPHA: return 7;
			case Context3DBlendFactor.DESTINATION_COLOR: return 8;
			case Context3DBlendFactor.ONE_MINUS_DESTINATION_COLOR: return 9;
			default: return 1; // ONE
			}
		}

		// ADAPTATION: no depth buffer in the software reference yet (the draw order is the depth
		// order); the state is kept for when one exists.
		public function setDepthTest(depthMask:Boolean, passCompareMode:String):void
		{
		}

		public function setCulling(triangleFaceToCull:String):void
		{
			cullFace = triangleFaceToCull == Context3DTriangleFace.FRONT ? 1 :
				triangleFaceToCull == Context3DTriangleFace.BACK ? 2 :
				triangleFaceToCull == Context3DTriangleFace.FRONT_AND_BACK ? 3 : 0;
		}

		public function setScissorRectangle(rectangle:Rectangle):void
		{
			scissor = rectangle;
		}

		public function drawTriangles(indexBuffer:IndexBuffer3D, firstIndex:int = 0, numTriangles:int = -1):void
		{
			if (target() == null || currentProgram == null || indexBuffer == null) {
				return;
			}
			var buffers:Array = [], offsets:Array = [], formats:Array = [], strides:Array = [], textureData:Array = [];
			for (var i:int = 0; i < 8; i++) {
				var buffer:VertexBuffer3D = attributeBuffers[i];
				buffers[i] = buffer == null ? null : buffer.data;
				offsets[i] = buffer == null ? 0 : attributeOffsets[i];
				formats[i] = buffer == null ? 0 : attributeFormats[i];
				strides[i] = buffer == null ? 0 : buffer.data32PerVertex;
				var texture:Texture = textures[i];
				textureData[i] = texture == null ? null : texture.bitmapData;
			}
			Stage3DRender.drawTriangles(target(), currentProgram.vertexCode, currentProgram.fragmentCode,
				buffers, offsets, formats, strides,
				vertexConstants, fragmentConstants, textureData,
				indexBuffer.data, firstIndex, numTriangles,
				blendSource, blendDestination, cullFace,
				scissor == null ? -1 : int(scissor.x), scissor == null ? -1 : int(scissor.y),
				scissor == null ? -1 : int(scissor.width), scissor == null ? -1 : int(scissor.height));
		}

		public function setRenderToTexture(texture:Texture, enableDepthAndStencil:Boolean = false, antiAlias:int = 0,
			surfaceSelector:int = 0):void
		{
			if (texture == null) {
				return;
			}
			if (texture.bitmapData == null) {
				texture.bitmapData = new BitmapData(texture.width, texture.height, true, 0);
			}
			renderTarget = texture.bitmapData;
		}

		public function setRenderToBackBuffer():void
		{
			renderTarget = null;
		}

		// the bitmap this context draws into: the back buffer, or a texture being rendered to
		private function target():BitmapData
		{
			return renderTarget != null ? renderTarget : backBuffer;
		}

		public function drawToBitmapData(destination:BitmapData):void
		{
			if (backBuffer == null || destination == null) {
				return;
			}
			destination.copyPixels(backBuffer, new Rectangle(0, 0, backBuffer.width, backBuffer.height), new Point(0, 0));
		}

		public function get driverInfo():String
		{
			return "FlashPorter Stage3D software reference";
		}

		public function dispose():void
		{
			backBuffer = null;
			renderTarget = null;
			currentProgram = null;
			textures = [];
			attributeBuffers = [];
		}
	}
}
