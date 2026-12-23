// flash.display3D.textures.VideoTexture: a video as a texture. Context3D.supportsVideoTexture is false here: none is ever made.
package flash.display3D.textures
{
	public final class VideoTexture extends TextureBase
	{
		public var videoWidth:int = 0;
		public var videoHeight:int = 0;

		public function attachNetStream(netStream:Object):void {}
		public function attachCamera(theCamera:Object):void {}
	}
}
