// flash.display3D.textures.TextureBase written in AS3 (tools/as2c/lib): base of Texture and CubeTexture.
package flash.display3D.textures
{
	import flash.display.BitmapData;
	import flash.display3D.Context3DTextureFormat;
	import flash.display3D.Stage3DRender;
	import flash.events.Event;
	import flash.events.EventDispatcher;
	import flash.utils.TimerQueue;

	public class TextureBase extends EventDispatcher
	{
		public var bitmapData:BitmapData;
		public var depthBuffer:BitmapData;
		public var stencilBuffer:BitmapData;
		public var width:int;
		public var height:int;
		public var format:String;

		public function TextureBase(width:int = 0, height:int = 0, format:String = "bgra")
		{
			super();
			this.width = width;
			this.height = height;
			this.format = format;
		}

		public static function textureFormatCode(format:String):int
		{
			switch (format) {
			case Context3DTextureFormat.BGR_PACKED: return 1;
			case Context3DTextureFormat.BGRA_PACKED: return 2;
			case Context3DTextureFormat.COMPRESSED: return 3;
			case Context3DTextureFormat.COMPRESSED_ALPHA: return 4;
			case Context3DTextureFormat.RGBA_HALF_FLOAT: return 5;
			default: return 0; // BGRA
			}
		}

		/* the GPU format tag of this texture's pictures: 0 RGBA8, 1 RGB565, 2 RGBA4 */
		public static function textureGpuFormat(format:String):int
		{
			switch (format) {
			case Context3DTextureFormat.BGR_PACKED: return 1;
			case Context3DTextureFormat.BGRA_PACKED: return 2;
			default: return 0;
			}
		}

		// Event "textureReady" of an async upload, once the frame's code has run. ADAPTATION: the picture is there at
		// once; one this runtime cannot read says so too (its reason is in the log), or the game would wait for ever
		protected function readySoon():void
		{
			var self:TextureBase = this;
			TimerQueue.add(function():void { self.dispatchEvent(new Event("textureReady")); }, 0, [], false);
		}

		public function dispose():void
		{
			if (bitmapData != null) {
				Stage3DRender.disposeResource(bitmapData, 1);
			}
			bitmapData = null;
			depthBuffer = null;
			stencilBuffer = null;
		}
	}
}
