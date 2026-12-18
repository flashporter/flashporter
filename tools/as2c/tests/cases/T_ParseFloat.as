package
{
	// parseFloat(s) was translated as Number(s) (2026-12-16): parseFloat("3.5e2px") gave NaN (Flash: 350),
	// parseFloat("") gave 0 (Flash: NaN) and parseFloat("0x10") gave 16 (Flash: 0). parseFloat reads the
	// longest decimal number at the start of the string and ignores the rest (ECMA-262 15.1.2.3).
	public class T_ParseFloat
	{
		public static function run():void
		{
			trace(parseFloat("3.5e2px"), parseFloat("12abc"), parseFloat("  -0.25 "), parseFloat(".5"), parseFloat("+7."));
			trace(parseFloat(""), parseFloat("abc"), parseFloat("  "), parseFloat("."), parseFloat("e5"));
			trace(parseFloat("0x10"), parseFloat("1e"), parseFloat("1e+"), parseFloat("2E-3x"), parseFloat("1.2.3"));
			trace(parseFloat("Infinity"), parseFloat("-Infinityx") /* NaN: a letter after Infinity (Ruffle avm2/parse_float "Infinitya") */, parseFloat("inf"), parseFloat("100"), parseFloat("007"));
			var s:String = "42.5%";
			trace(parseFloat(s) * 2, Number(s));
		}
	}
}
