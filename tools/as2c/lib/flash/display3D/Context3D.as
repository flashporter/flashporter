// flash.display3D.Context3D written in AS3 (tools/as2c/lib): the context state (back buffer,
// constants, buffers, program, textures, blend / cull / scissor) of a Stage3D. The AGAL
// interpreter and the rasterizer are C (flash/stage3d_render.c, called through Stage3DRender).
package flash.display3D
{
	import flash.display.BitmapData;
	import flash.display.Stage3D;
	import flash.display3D.textures.CubeTexture;
	import flash.display3D.textures.RectangleTexture;
	import flash.display3D.textures.Texture;
	import flash.display3D.textures.TextureBase;
	import flash.display3D.textures.VideoTexture;
	import flash.errors.IllegalOperationError;
	import flash.events.EventDispatcher;
	import flash.geom.Matrix3D;
	import flash.geom.Point;
	import flash.geom.Rectangle;
	import flash.utils.ByteArray;
	import flash.utils.Endian;

	public class Context3D extends EventDispatcher
	{
		public var enableErrorChecking:Boolean = false;
		private var stage3D:Stage3D; // where present puts the picture
		/* Slot 0 on a hardware backend is the GPU-accelerated context; other Stage3D slots
		   (and all contexts on the CPU reference) use the software rasterizer. */
		private var useHardware:Boolean = false;
		private var backBuffer:BitmapData;
		private var backDepth:BitmapData;
		private var backStencil:BitmapData;
		private var renderTarget:BitmapData;
		private var renderDepth:BitmapData;
		private var renderStencil:BitmapData;
		private var currentProgram:Program3D;
		private var vertexConstants:Vector.<Number> = new Vector.<Number>(128 * 4);
		private var fragmentConstants:Vector.<Number> = new Vector.<Number>(64 * 4);
		private var textures:Array = [];
		private var samplerStates:Array = null; // Program3D.sampledCode's; null: none was ever set
		private var samplerFixed:Array;
		private var drawBuffers:Array = new Array(8);
		private var drawOffsets:Array = new Array(8);
		private var drawFormats:Array = new Array(8);
		private var drawStrides:Array = new Array(8);
		private var drawTextures:Array = new Array(8);
		private var drawCubeFaces:Array = new Array(48);
		private var cubeMask:int = 0; // bit i: textures[i] is a CubeTexture
		private var matrixScratch:Vector.<Number> = new Vector.<Number>(16);
		private var blendSource:int = 1; // ONE
		private var blendDestination:int = 0; // ZERO
		private var cullFace:int = 2; // BACK, as Flash's default
		private var depthMask:Boolean = true;
		private var depthCompare:int = 2; // LESS, as Flash's default
		/* stencil state per face: index 0 front, 1 back; Flash's defaults always/keep */
		private var stencilCompare:Array = [0, 0];
		private var stencilPass:Array = [0, 0];
		private var stencilDepthFail:Array = [0, 0];
		private var stencilStencilFail:Array = [0, 0];
		private var stencilRef:int = 0;
		private var stencilReadMask:int = 255;
		private var stencilWriteMask:int = 255;
		private var backStencilEnabled:Boolean = false;
		private var renderStencilEnabled:Boolean = false;
		private var colorMaskR:Boolean = true;
		private var colorMaskG:Boolean = true;
		private var colorMaskB:Boolean = true;
		private var colorMaskA:Boolean = true;
		private var disposed:Boolean = false;
		private var scissor:Rectangle;
		private var shown:Boolean = false; // the back buffer is on show: present() was the last to use it
		private var waits:Boolean = false; // a clear that waits for the next draw (clearWaiting)
		private var waitRed:Number = 0;
		private var waitGreen:Number = 0;
		private var waitBlue:Number = 0;
		private var waitAlpha:Number = 1;
		private var waitDepth:Number = 1;
		private var waitStencil:uint = 0;
		private var waitMask:uint = 0;

		public function Context3D(owner:Stage3D = null)
		{
			super();
			stage3D = owner;
			useHardware = Stage3DRender.isHardware() && (stage3D == null || stage3D.index == 0);
		}

		public static function get supportsVideoTexture():Boolean { return false; }

		public function get backBufferWidth():int { return backBuffer != null ? backBuffer.width : 0; }
		public function get backBufferHeight():int { return backBuffer != null ? backBuffer.height : 0; }
		public var maxBackBufferWidth:int = 2048;
		public var maxBackBufferHeight:int = 2048;
		public function get profile():String { return Context3DProfile.BASELINE; }
		public function get totalGPUMemory():Number { return 0; } // ADAPTATION: not measured

		public function configureBackBuffer(width:int, height:int, antiAlias:int, enableDepthAndStencil:Boolean,
			preserveDrawingBuffer:Boolean = false):void
		{
			backBuffer = new BitmapData(width, height, false, 0xFF000000);
			shown = waits = false;
			backStencilEnabled = enableDepthAndStencil;
			var soft:Boolean = enableDepthAndStencil && !useHardware;
			backDepth = soft ? new BitmapData(width, height, false, 0) : null;
			backStencil = soft ? new BitmapData(width, height, false, 0) : null;
			renderTarget = null;
			renderDepth = null;
			renderStencil = null;
		}

		public function clear(red:Number = 0, green:Number = 0, blue:Number = 0, alpha:Number = 1,
			depth:Number = 1, stencil:uint = 0, mask:uint = 0xFFFFFFFF):void
		{
			if (renderTarget == null && (shown || waits)) {
				if (waits && (mask & 7) != 7) {
					clearWaiting(); // this one leaves a part of what the waiting one clears
				} else {
					shown = false;
					waits = true;
					waitRed = red;
					waitGreen = green;
					waitBlue = blue;
					waitAlpha = alpha;
					waitDepth = depth;
					waitStencil = stencil;
					waitMask = mask;
					return;
				}
			}
			clearNow(red, green, blue, alpha, depth, stencil, mask);
		}

		// ADAPTATION: there is one back buffer, not two that present() swaps. A clear of it that comes after present (Starling
		// clears right after it) waits for the next draw, or the picture on show would be the one it clears
		private function clearWaiting():void
		{
			shown = false;
			if (waits) {
				waits = false;
				clearNow(waitRed, waitGreen, waitBlue, waitAlpha, waitDepth, waitStencil, waitMask);
			}
		}

		// the picture present() gave to the stage (for tests)
		public function get shownPicture():BitmapData { return backBuffer; }

		private function clearNow(red:Number, green:Number, blue:Number, alpha:Number, depth:Number, stencil:uint, mask:uint):void
		{
			var m:uint = targetHasStencil() ? mask : (mask & 0xFFFFFFFB); /* no stencil buffer: do not clear one */
			if (renderTarget != null && !renderStencilEnabled) {
				m &= 1; /* a texture without a depth buffer */
			}
			if (useHardware) {
				Stage3DRender.clearStencil(target(), depthTarget(), stencilTarget(), red, green, blue, alpha, depth, stencil, m);
			} else {
				Stage3DRender.clearStencilSoftware(target(), depthTarget(), stencilTarget(), red, green, blue, alpha, depth, stencil, m);
			}
		}

		private function targetHasStencil():Boolean
		{
			return renderTarget != null ? renderStencilEnabled : backStencilEnabled;
		}

		// ADAPTATION: the software reference draws into the bitmap that is the picture; Flash swaps
		// the buffers here. The platform composites this bitmap into the stage picture, behind the
		// display list, at the Stage3D's place.
		public function present():void
		{
			clearWaiting(); // a frame of a clear alone
			shown = true;
			Stage3DRender.presentSlot(backBuffer, stage3D != null ? stage3D.x : 0, stage3D != null ? stage3D.y : 0,
				stage3D == null || stage3D.visible, stage3D != null ? stage3D.index : 0);
		}

		public function createProgram():Program3D
		{
			return new Program3D();
		}

		public function createVertexBuffer(numVertices:int, data32PerVertex:int, bufferUsage:String = "staticDraw"):VertexBuffer3D
		{
			return new VertexBuffer3D(numVertices, data32PerVertex, bufferUsage);
		}

		public function createIndexBuffer(numIndices:int, bufferUsage:String = "staticDraw"):IndexBuffer3D
		{
			return new IndexBuffer3D(numIndices, bufferUsage);
		}

		public function createTexture(width:int, height:int, format:String, optimizeForRenderToTexture:Boolean,
			streamingLevels:int = 0):Texture
		{
			return new Texture(width, height, format);
		}

		public function createCubeTexture(size:int, format:String, optimizeForRenderToTexture:Boolean,
			streamingLevels:int = 0):CubeTexture
		{
			return new CubeTexture(size, format);
		}

		public function createRectangleTexture(width:int, height:int, format:String, optimizeForRenderToTexture:Boolean):RectangleTexture
		{
			return new RectangleTexture(width, height, format);
		}

		public function createVideoTexture():VideoTexture
		{
			throw new IllegalOperationError("Error #2014: Feature is not available at this time.", 2014);
		}

		// what the program's own sampler says (AGAL) is replaced until the next setProgram; with "ignoresampler" in the program it
		// stays
		public function setSamplerStateAt(sampler:int, wrap:String, filter:String, mipfilter:String):void
		{
			if (sampler < 0 || sampler > 7)
				throw new RangeError("Error #3724: Sampler State Index is out of range.", 3724);
			var w:int = [Context3DWrapMode.CLAMP, Context3DWrapMode.REPEAT, Context3DWrapMode.CLAMP_U_REPEAT_V, Context3DWrapMode.REPEAT_U_CLAMP_V].indexOf(wrap);
			var f:int = [Context3DTextureFilter.NEAREST, Context3DTextureFilter.LINEAR, Context3DTextureFilter.ANISOTROPIC2X,
				Context3DTextureFilter.ANISOTROPIC4X, Context3DTextureFilter.ANISOTROPIC8X, Context3DTextureFilter.ANISOTROPIC16X].indexOf(filter);
			var m:int = [Context3DMipFilter.MIPNONE, Context3DMipFilter.MIPNEAREST, Context3DMipFilter.MIPLINEAR].indexOf(mipfilter);
			if (w < 0 || f < 0 || m < 0)
				throw new ArgumentError("Error #2008: Parameter " + (w < 0 ? "wrap" : f < 0 ? "filter" : "mipfilter") + " must be one of the accepted values.", 2008);
			if (samplerStates == null) {
				samplerStates = [-1, -1, -1, -1, -1, -1, -1, -1];
				samplerFixed = [false, false, false, false, false, false, false, false];
			}
			samplerStates[sampler] = w << 20 | m << 24 | f << 28;
			samplerFixed[sampler] = true;
		}

		public function setProgramConstantsFromByteArray(programType:String, firstRegister:int, numRegisters:int, data:ByteArray, byteArrayOffset:uint):void
		{
			var constants:Vector.<Number> = programType == Context3DProgramType.VERTEX ? vertexConstants : fragmentConstants;
			var at:uint = data.position, endian:String = data.endian;
			data.position = byteArrayOffset;
			data.endian = Endian.LITTLE_ENDIAN;
			for (var i:int = 0; i < numRegisters * 4; i++) {
				var value:Number = data.readFloat();
				if (firstRegister * 4 + i < constants.length)
					constants[firstRegister * 4 + i] = value;
			}
			data.position = at;
			data.endian = endian;
		}

		public function setProgram(program:Program3D):void
		{
			currentProgram = program;
			if (samplerStates != null)
				samplerFixed = [false, false, false, false, false, false, false, false];
		}

		public function setProgramConstantsFromVector(programType:String, firstRegister:int, data:Vector.<Number>,
			numRegisters:int = -1):void
		{
			var registers:int = numRegisters < 0 ? int(data.length / 4) : numRegisters;
			var constants:Vector.<Number> = programType == Context3DProgramType.VERTEX ? vertexConstants : fragmentConstants;
			if (registers > 0 && firstRegister >= 0) {
				/* one native bulk copy (Stage3DRender.copyConstants) instead of a register-by-register AS3 loop */
				Stage3DRender.copyConstants(constants, firstRegister * 4, data, registers * 4);
				return;
			}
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
			matrix.copyRawDataTo(matrixScratch, 0, transposedMatrix);
			if (firstRegister >= 0) {
				Stage3DRender.copyConstants(constants, firstRegister * 4, matrixScratch, 16);
				return;
			}
			for (var i:int = 0; i < 16; i++) {
				if (firstRegister * 4 + i < constants.length) {
					constants[firstRegister * 4 + i] = matrixScratch[i];
				}
			}
		}

		public function setVertexBufferAt(index:int, buffer:VertexBuffer3D, bufferOffset:int = 0,
			format:String = "float4"):void
		{
			/* 1..4: float1..float4; 5: packed unsigned bytes4 (one 32-bit word, decoded as 4 normalised bytes) */
			var fmt:int = format == Context3DVertexBufferFormat.FLOAT_3 ? 3 :
				format == Context3DVertexBufferFormat.FLOAT_2 ? 2 :
				format == Context3DVertexBufferFormat.FLOAT_1 ? 1 :
				format == Context3DVertexBufferFormat.BYTES_4 ? 5 : 4;
			/* the arrays a draw passes to Stage3DRender are kept up to date here instead of being rebuilt in
			   every drawTriangles: a vertex buffer's data ByteArray and layout stay the same (uploads copy in) */
			drawBuffers[index] = buffer == null ? null : buffer.data;
			drawOffsets[index] = buffer == null ? 0 : bufferOffset;
			drawFormats[index] = buffer == null ? 0 : fmt;
			drawStrides[index] = buffer == null ? 0 : buffer.data32PerVertex;
		}

		public function setTextureAt(sampler:int, texture:TextureBase):void
		{
			textures[sampler] = texture;
			var cube:CubeTexture = texture as CubeTexture;
			if (cube != null) {
				cubeMask = cubeMask | (1 << sampler);
			} else {
				cubeMask = cubeMask & ~(1 << sampler);
			}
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

		public function setDepthTest(depthMask:Boolean, passCompareMode:String):void
		{
			this.depthMask = depthMask;
			this.depthCompare = compareNumber(passCompareMode);
		}

		private static function compareNumber(mode:String):int
		{
			switch (mode) {
			case Context3DCompareMode.ALWAYS: return 0;
			case Context3DCompareMode.NEVER: return 1;
			case Context3DCompareMode.LESS: return 2;
			case Context3DCompareMode.LESS_EQUAL: return 3;
			case Context3DCompareMode.EQUAL: return 4;
			case Context3DCompareMode.GREATER_EQUAL: return 5;
			case Context3DCompareMode.GREATER: return 6;
			case Context3DCompareMode.NOT_EQUAL: return 7;
			default: return 2; // LESS
			}
		}

		public function setCulling(triangleFaceToCull:String):void
		{
			cullFace = triangleFaceToCull == Context3DTriangleFace.FRONT ? 1 :
				triangleFaceToCull == Context3DTriangleFace.BACK ? 2 :
				triangleFaceToCull == Context3DTriangleFace.FRONT_AND_BACK ? 3 : 0;
		}

		public function setColorMask(red:Boolean, green:Boolean, blue:Boolean, alpha:Boolean):void
		{
			colorMaskR = red;
			colorMaskG = green;
			colorMaskB = blue;
			colorMaskA = alpha;
		}

		public function setScissorRectangle(rectangle:Rectangle):void
		{
			scissor = rectangle;
		}

		public function setStencilActions(triangleFace:String = "frontAndBack", compareMode:String = "always",
			actionOnBothPass:String = "keep", actionOnDepthFail:String = "keep",
			actionOnDepthPassStencilFail:String = "keep"):void
		{
			var cmp:int = compareNumber(compareMode);
			var pass:int = stencilActionNumber(actionOnBothPass);
			var dfail:int = stencilActionNumber(actionOnDepthFail);
			var sfail:int = stencilActionNumber(actionOnDepthPassStencilFail);
			if (triangleFace == Context3DTriangleFace.FRONT || triangleFace == Context3DTriangleFace.FRONT_AND_BACK) {
				stencilCompare[0] = cmp;
				stencilPass[0] = pass;
				stencilDepthFail[0] = dfail;
				stencilStencilFail[0] = sfail;
			}
			if (triangleFace == Context3DTriangleFace.BACK || triangleFace == Context3DTriangleFace.FRONT_AND_BACK) {
				stencilCompare[1] = cmp;
				stencilPass[1] = pass;
				stencilDepthFail[1] = dfail;
				stencilStencilFail[1] = sfail;
			}
		}

		private static function stencilActionNumber(action:String):int
		{
			switch (action) {
			case Context3DStencilAction.ZERO: return 1;
			case Context3DStencilAction.SET: return 2;
			case Context3DStencilAction.INVERT: return 3;
			case Context3DStencilAction.INCREMENT_SATURATE: return 4;
			case Context3DStencilAction.DECREMENT_SATURATE: return 5;
			case Context3DStencilAction.INCREMENT_WRAP: return 6;
			case Context3DStencilAction.DECREMENT_WRAP: return 7;
			default: return 0; // KEEP
			}
		}

		public function setStencilReferenceValue(referenceValue:uint, readMask:uint = 255, writeMask:uint = 255):void
		{
			stencilRef = referenceValue & 255;
			stencilReadMask = readMask & 255;
			stencilWriteMask = writeMask & 255;
		}

		public function drawTriangles(indexBuffer:IndexBuffer3D, firstIndex:int = 0, numTriangles:int = -1):void
		{
			var tgt:BitmapData = renderTarget != null ? renderTarget : backBuffer;
			if (tgt == null || currentProgram == null || indexBuffer == null) {
				return;
			}
			if (renderTarget == null) {
				clearWaiting();
			}
			var dpt:BitmapData = renderTarget != null ? renderDepth : backDepth;
			var stt:BitmapData = renderTarget != null ? renderStencil : backStencil;
			var stOn:Boolean = renderTarget != null ? renderStencilEnabled : backStencilEnabled;
			var hasCube:Boolean = cubeMask != 0;
			var fragment:ByteArray = samplerStates != null ? currentProgram.sampledCode(samplerStates, samplerFixed) : currentProgram.fragmentCode;
			/* attribute buffers/offsets/formats/strides were filled by setVertexBufferAt; a texture's bitmapData
			   (or a cube's faces) can be replaced by a later upload, so the sampler slots are refreshed here */
			var slotCount:int = textures.length;
			if (slotCount > 8) {
				slotCount = 8;
			}
			for (var i:int = 0; i < slotCount; i++) {
				var texture:TextureBase = textures[i];
				if ((cubeMask & (1 << i)) != 0) {
					var cube:CubeTexture = texture as CubeTexture;
					for (var f:int = 0; f < 6; f++) {
						drawCubeFaces[i * 6 + f] = cube.faces[f];
					}
					drawTextures[i] = cube.faces[0];
				} else {
					drawTextures[i] = texture == null ? null : texture.bitmapData;
				}
			}
			var cmask:int = (colorMaskR ? 1 : 0) | (colorMaskG ? 2 : 0) | (colorMaskB ? 4 : 0) | (colorMaskA ? 8 : 0);
			// a texture rendered to without a depth buffer has no depth test (the hardware backend makes none for it then)
			var depthOn:Boolean = renderTarget == null || renderStencilEnabled;
			var sx:int = scissor == null ? -1 : int(scissor.x);
			var sy:int = scissor == null ? -1 : int(scissor.y);
			var sw:int = scissor == null ? -1 : int(scissor.width);
			var sh:int = scissor == null ? -1 : int(scissor.height);
			if (useHardware) {
				Stage3DRender.drawTrianglesStencil(tgt, dpt, stt,
					currentProgram.vertexCode, fragment,
					drawBuffers, drawOffsets, drawFormats, drawStrides,
					vertexConstants, fragmentConstants, drawTextures, hasCube ? drawCubeFaces : null,
					indexBuffer.data, firstIndex, numTriangles,
					blendSource, blendDestination, cullFace,
					depthOn && depthMask, depthOn ? depthCompare : 0, cmask,
					sx, sy, sw, sh,
					stOn ? stencilCompare[0] : 0, stOn ? stencilPass[0] : 0, stOn ? stencilDepthFail[0] : 0, stOn ? stencilStencilFail[0] : 0,
					stOn ? stencilCompare[1] : 0, stOn ? stencilPass[1] : 0, stOn ? stencilDepthFail[1] : 0, stOn ? stencilStencilFail[1] : 0,
					stOn ? stencilRef : 0, stOn ? stencilReadMask : 255, stOn ? stencilWriteMask : 255);
			} else {
				Stage3DRender.drawTrianglesStencilSoftware(tgt, dpt, stt,
					currentProgram.vertexCode, fragment,
					drawBuffers, drawOffsets, drawFormats, drawStrides,
					vertexConstants, fragmentConstants, drawTextures, hasCube ? drawCubeFaces : null,
					indexBuffer.data, firstIndex, numTriangles,
					blendSource, blendDestination, cullFace,
					depthOn && depthMask, depthOn ? depthCompare : 0, cmask,
					sx, sy, sw, sh,
					stOn ? stencilCompare[0] : 0, stOn ? stencilPass[0] : 0, stOn ? stencilDepthFail[0] : 0, stOn ? stencilStencilFail[0] : 0,
					stOn ? stencilCompare[1] : 0, stOn ? stencilPass[1] : 0, stOn ? stencilDepthFail[1] : 0, stOn ? stencilStencilFail[1] : 0,
					stOn ? stencilRef : 0, stOn ? stencilReadMask : 255, stOn ? stencilWriteMask : 255);
			}
		}

		public function setRenderToTexture(texture:TextureBase, enableDepthAndStencil:Boolean = false, antiAlias:int = 0,
			surfaceSelector:int = 0):void
		{
			if (texture == null) {
				return;
			}
			var hw:Boolean = useHardware;
			renderStencilEnabled = enableDepthAndStencil;
			var cube:CubeTexture = texture as CubeTexture;
			if (cube != null && surfaceSelector >= 0 && surfaceSelector < 6) {
				if (cube.faces[surfaceSelector] == null) {
					cube.faces[surfaceSelector] = new BitmapData(cube.size, cube.size, true, 0);
				}
				renderTarget = cube.faces[surfaceSelector];
				if (enableDepthAndStencil && !hw) {
					if (cube.depthBuffer == null || cube.depthBuffer.width != cube.size || cube.depthBuffer.height != cube.size) {
						cube.depthBuffer = new BitmapData(cube.size, cube.size, false, 0);
						cube.stencilBuffer = new BitmapData(cube.size, cube.size, false, 0);
					}
					renderDepth = cube.depthBuffer;
					renderStencil = cube.stencilBuffer;
				} else {
					renderDepth = null;
					renderStencil = null;
				}
				if (surfaceSelector == 0 || cube.bitmapData == null) {
					cube.bitmapData = renderTarget;
				}
				return;
			}
			if (texture.bitmapData == null) {
				texture.bitmapData = new BitmapData(texture.width, texture.height, true, 0);
			}
			renderTarget = texture.bitmapData;
			if (enableDepthAndStencil && !hw) {
				if (texture.depthBuffer == null || texture.depthBuffer.width != texture.width || texture.depthBuffer.height != texture.height) {
					texture.depthBuffer = new BitmapData(texture.width, texture.height, false, 0);
					texture.stencilBuffer = new BitmapData(texture.width, texture.height, false, 0);
				}
				renderDepth = texture.depthBuffer;
				renderStencil = texture.stencilBuffer;
			} else {
				renderDepth = null;
				renderStencil = null;
			}
		}

		public function setRenderToBackBuffer():void
		{
			renderTarget = null;
			renderDepth = null;
			renderStencil = null;
			renderStencilEnabled = false;
		}

		// the bitmap this context draws into: the back buffer, or a texture being rendered to
		private function target():BitmapData
		{
			return renderTarget != null ? renderTarget : backBuffer;
		}

		private function depthTarget():BitmapData
		{
			return renderTarget != null ? renderDepth : backDepth;
		}

		private function stencilTarget():BitmapData
		{
			return renderTarget != null ? renderStencil : backStencil;
		}

		public function drawToBitmapData(destination:BitmapData):void
		{
			if (backBuffer == null || destination == null) {
				return;
			}
			if (waits) {
				clearWaiting();
			}
			if (Stage3DRender.drawToBitmapData(backBuffer, destination)) {
				return;
			}
			destination.copyPixels(backBuffer, new Rectangle(0, 0, backBuffer.width, backBuffer.height), new Point(0, 0), null, null, false);
		}

		public function get driverInfo():String
		{
			return disposed ? "Disposed" : "FlashPorter Stage3D software reference";
		}

		public function dispose():void
		{
			Stage3DRender.disposeResource(backBuffer, 3);
			disposed = true;
			backBuffer = null;
			backDepth = null;
			backStencil = null;
			renderTarget = null;
			renderDepth = null;
			renderStencil = null;
			currentProgram = null;
			textures = [];
			cubeMask = 0;
		}
	}
}
