package {
	/** 2026-12-18, Big Pixel Racing: its MuteButton (in the empty package) extends bps.gameapi.displayObjects.MuteButton by
	 * the full name: the two had one C name and the class extended itself (struct MuteButton { MUTEBUTTON_FIELDS }). */
	public class T_ClassNamesSame {
		public static function run():void {
			var a:CaseSame = new CaseSame();
			var b:casepkg3.CaseSame = new casepkg3.CaseSame();
			trace(a.name());
			trace(b.name());
			trace(a is casepkg3.CaseSame, b is CaseSame);
		}
	}
}
