// flash.accessibility (2026-12-23): a component that describes itself to a screen reader did not translate: AccessibilityImplementation,
// ISearchableText, ISimpleTextSelection and InteractiveObject.accessibilityImplementation were missing.
package {
	import flash.accessibility.Accessibility;
	import flash.accessibility.AccessibilityImplementation;
	import flash.accessibility.AccessibilityProperties;
	import flash.display.Sprite;

	public class T_Accessibility extends AccessibilityImplementation {
		override public function get_accRole(childID:uint):uint { return 0x2B; }
		override public function get_accName(childID:uint):String { return "Play"; }

		public static function run():void {
			var button:Sprite = new Sprite();
			var plain:AccessibilityImplementation = new AccessibilityImplementation();
			trace(button.accessibilityImplementation, plain.stub, plain.get_accName(0), plain.getChildIDArray());
			button.accessibilityImplementation = new T_Accessibility();
			trace(button.accessibilityImplementation.get_accRole(0), button.accessibilityImplementation.get_accName(0));
			button.accessibilityProperties = new AccessibilityProperties();
			button.accessibilityProperties.name = "Play";
			if (Accessibility.active)
				trace("a screen reader?");
			Accessibility.updateProperties();
			Accessibility.sendEvent(button, 0, 0x8005);
		}
	}
}
