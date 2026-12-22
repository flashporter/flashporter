package {
	import flash.utils.getDefinitionByName;
	import flash.utils.getQualifiedClassName;

	/** 2026-12-18, Big Pixel Racing: its MuteButton (in the empty package) extends bps.gameapi.displayObjects.MuteButton by
	 * the full name: the two had one C name and the class extended itself (struct MuteButton { MUTEBUTTON_FIELDS }). */
	public class T_ClassNamesSame {
		public static function run():void {
			var a:CaseSame = new CaseSame();
			var b:casepkg3.CaseSame = new casepkg3.CaseSame();
			trace(a.name());
			trace(b.name());
			trace(a is casepkg3.CaseSame, b is CaseSame);
			// 2026-12-23, Doodle God: its element pictures are the classes air.png, airplane.png...: getDefinition gave the
			// first class called png for each
			for each (var name:String in ["CaseSame", "casepkg3.CaseSame", "casepkg3::CaseSame"]) {
				var c:Class = getDefinitionByName(name) as Class;
				var o:Object = new c();
				trace(name, o.name(), getQualifiedClassName(o), getQualifiedClassName(c));
			}
		}
	}
}
