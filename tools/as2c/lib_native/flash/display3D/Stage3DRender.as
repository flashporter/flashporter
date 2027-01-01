// Declarations only (tools/as2c/lib_native): the C functions of the Stage3D software reference
// (flash/stage3d.h) that the AS3 library calls. Not a Flash class.
package flash.display3D
{
	import flash.display.BitmapData;
	import flash.utils.ByteArray;

	public class Stage3DRender
	{
		public static function clear(target:BitmapData, depthTarget:BitmapData,
			red:Number, green:Number, blue:Number, alpha:Number, depth:Number, mask:uint):void { }

		public static function clearStencil(target:BitmapData, depthTarget:BitmapData, stencilTarget:BitmapData,
			red:Number, green:Number, blue:Number, alpha:Number, depth:Number, stencil:Number, mask:uint):void { }

		public static function clearStencilSoftware(target:BitmapData, depthTarget:BitmapData, stencilTarget:BitmapData,
			red:Number, green:Number, blue:Number, alpha:Number, depth:Number, stencil:Number, mask:uint):void { }

		public static function present(backBuffer:BitmapData, x:Number, y:Number):void { }

		public static function presentSlot(backBuffer:BitmapData, x:Number, y:Number, visible:Boolean, slot:int):void { }

		public static function copyNumbers(dst:Vector.<Number>, dstAt:int, src:Vector.<Number>, count:int):void { }

		public static function copyConstants(dst:Vector.<Number>, dstAt:int, src:Vector.<Number>, count:int):void { }

		public static function copyMatrixTo(dst:Vector.<Number>, dstAt:int, src:Vector.<Number>, transpose:Boolean):void { }

		public static function mulMatrix(out:Vector.<Number>, a:Vector.<Number>, b:Vector.<Number>):void { }

		public static function invertMatrix(m:Vector.<Number>):Boolean { return false; }

		public static function bufferMade(buffer:ByteArray, dynamic_:Boolean):void { }

		public static function copyFloats(dst:ByteArray, dstAt:int, src:Vector.<Number>, count:int):void { }

		public static function copyFloatBytes(dst:ByteArray, dstAt:int, src:ByteArray, byteOffset:uint, count:int):void { }

		public static function copyIndices(dst:ByteArray, dstAt:int, src:Vector.<uint>, count:int):void { }

		public static function copyIndexBytes(dst:ByteArray, dstAt:int, src:ByteArray, byteOffset:uint, count:int):void { }

		public static function isHardware():Boolean { return false; }

		public static function drawToBitmapData(backBuffer:BitmapData, destination:BitmapData):Boolean { return false; }

		public static function disposeResource(key:Object, kind:int):void { }

		/* uncompressed texture upload from a ByteArray: format 0 BGRA, 1 BGR_PACKED (565),
		 * 2 BGRA_PACKED (4444), 5 RGBA_HALF_FLOAT; returns a BitmapData or null when unsupported */
		public static function textureFromByteArray(width:int, height:int, format:int, data:ByteArray, byteOffset:int):BitmapData { return null; }

		public static function setTextureMeta(picture:BitmapData, format:int, mipmap:Boolean):void { }

		public static function texturePremultiply(picture:BitmapData):void { }

		public static function textureUpdate(picture:BitmapData, source:BitmapData):void { }

		public static function textureFromETC1(width:int, height:int, data:ByteArray, byteOffset:int):BitmapData { return null; }

		public static function textureFromETC1Alpha(width:int, height:int, data:ByteArray, byteOffset:int):BitmapData { return null; }

		/** the next smaller level of a picture made by the two above; length: its bytes */
		public static function addETC1Level(picture:BitmapData, width:int, height:int, data:ByteArray, byteOffset:int, length:int):void { }

		public static function atfUnsupported(format:int):void { }

		public static function drawTriangles(target:BitmapData, depthTarget:BitmapData,
			vertexProgram:ByteArray, fragmentProgram:ByteArray,
			attributeBuffers:Array, attributeOffsets:Array, attributeFormats:Array, attributeStrides:Array,
			vertexConstants:Vector.<Number>, fragmentConstants:Vector.<Number>, textures:Array, cubeFaces:Array,
			indices:Object, firstIndex:int, triangleCount:int,
			blendSource:int, blendDestination:int, cullFace:int,
			depthMask:Boolean, depthCompare:int, colorMask:int,
			scissorX:int, scissorY:int, scissorWidth:int, scissorHeight:int):void { }

		public static function drawTrianglesStencil(target:BitmapData, depthTarget:BitmapData, stencilTarget:BitmapData,
			vertexProgram:ByteArray, fragmentProgram:ByteArray,
			attributeBuffers:Array, attributeOffsets:Array, attributeFormats:Array, attributeStrides:Array,
			vertexConstants:Vector.<Number>, fragmentConstants:Vector.<Number>, textures:Array, cubeFaces:Array,
			indices:Object, firstIndex:int, triangleCount:int,
			blendSource:int, blendDestination:int, cullFace:int,
			depthMask:Boolean, depthCompare:int, colorMask:int,
			scissorX:int, scissorY:int, scissorWidth:int, scissorHeight:int,
			stencilFrontCompare:int, stencilFrontPass:int, stencilFrontDepthFail:int, stencilFrontStencilFail:int,
			stencilBackCompare:int, stencilBackPass:int, stencilBackDepthFail:int, stencilBackStencilFail:int,
			stencilRef:int, stencilReadMask:int, stencilWriteMask:int):void { }

		public static function drawTrianglesStencilSoftware(target:BitmapData, depthTarget:BitmapData, stencilTarget:BitmapData,
			vertexProgram:ByteArray, fragmentProgram:ByteArray,
			attributeBuffers:Array, attributeOffsets:Array, attributeFormats:Array, attributeStrides:Array,
			vertexConstants:Vector.<Number>, fragmentConstants:Vector.<Number>, textures:Array, cubeFaces:Array,
			indices:Object, firstIndex:int, triangleCount:int,
			blendSource:int, blendDestination:int, cullFace:int,
			depthMask:Boolean, depthCompare:int, colorMask:int,
			scissorX:int, scissorY:int, scissorWidth:int, scissorHeight:int,
			stencilFrontCompare:int, stencilFrontPass:int, stencilFrontDepthFail:int, stencilFrontStencilFail:int,
			stencilBackCompare:int, stencilBackPass:int, stencilBackDepthFail:int, stencilBackStencilFail:int,
			stencilRef:int, stencilReadMask:int, stencilWriteMask:int):void { }
	}
}
