// Declarations only (tools/as2c/lib_native): the C functions of the Stage3D software reference
// (flash/stage3d.h) that the AS3 library calls. Not a Flash class.
package flash.display3D
{
	import flash.display.BitmapData;
	import flash.utils.ByteArray;

	public class Stage3DRender
	{
		public static function clear(target:BitmapData, red:Number, green:Number, blue:Number, alpha:Number):void { }

		public static function drawTriangles(target:BitmapData,
			vertexProgram:ByteArray, fragmentProgram:ByteArray,
			attributeBuffers:Array, attributeOffsets:Array, attributeFormats:Array, attributeStrides:Array,
			vertexConstants:Vector.<Number>, fragmentConstants:Vector.<Number>, textures:Array,
			indices:Vector.<uint>, firstIndex:int, triangleCount:int,
			blendSource:int, blendDestination:int, cullFace:int,
			scissorX:int, scissorY:int, scissorWidth:int, scissorHeight:int):void { }
	}
}
