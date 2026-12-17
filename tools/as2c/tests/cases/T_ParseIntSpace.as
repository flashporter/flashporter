package {
	// parseInt skips Unicode white space before the number (it skipped only space, tab, CR and LF), and reads
	// null and undefined as the text "null" (parseInt's argument is a String), as Ruffle's avm2/parse_int
	public class T_ParseIntSpace {
		public static function run():void {
			trace(parseInt(String.fromCharCode(0x2000) + "123"));
			trace(parseInt(String.fromCharCode(0x3000, 0xA0, 0x0B, 0x0C) + "-42"));
			trace(parseInt(String.fromCharCode(0x2028, 0x202F) + "0x1f"));
			trace(parseInt(String.fromCharCode(0x2000) + "ff", 16));
			trace(parseInt(String.fromCharCode(305) + "1"));
			var u:*;
			trace(parseInt(u), parseInt(u, 32));
			var s:String = null;
			trace(parseInt(s), parseInt(s, 32));
			trace(parseInt("  7"), parseInt("\t8"));
		}
	}
}
