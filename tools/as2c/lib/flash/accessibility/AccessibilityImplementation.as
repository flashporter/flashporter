// flash.accessibility.AccessibilityImplementation: what a component tells a screen reader (InteractiveObject.accessibilityImplementation).
// There is no screen reader on the console (Capabilities.hasAccessibility is false): nothing ever asks one.
package flash.accessibility
{
	import flash.geom.Rectangle;

	public class AccessibilityImplementation
	{
		public var stub:Boolean = true;
		public var errno:uint = 0;

		public function AccessibilityImplementation() {}

		public function get_accRole(childID:uint):uint { return 0; }
		public function get_accName(childID:uint):String { return null; }
		public function get_accValue(childID:uint):String { return null; }
		public function get_accState(childID:uint):uint { return 0; }
		public function get_accDefaultAction(childID:uint):String { return null; }
		public function accDoDefaultAction(childID:uint):void {}
		public function isLabeledBy(labelBounds:Rectangle):Boolean { return false; }
		public function getChildIDArray():Array { return null; }
		public function accLocation(childID:uint):* { return null; }
		public function get_accSelection():Array { return null; }
		public function get_accFocus():uint { return 0; }
		public function accSelect(operation:uint, childID:uint):void {}
		public function get_selectionAnchorIndex():* { return undefined; }
		public function get_selectionActiveIndex():* { return undefined; }
	}
}
