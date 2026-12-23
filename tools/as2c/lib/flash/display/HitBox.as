// The bounds of a display object on the stage as DisplayObject.hitTestObject measured them (not a class of Flash).
package flash.display
{
	public class HitBox
	{
		public var stamp:uint; // GraphicsRaster.displayStamp() when they were measured
		public var any:Boolean; // false: the object has no content
		public var left:Number, top:Number, right:Number, bottom:Number;
	}
}
