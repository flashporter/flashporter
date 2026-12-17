// Converted from Ruffle's test tests/swfs/avm2/function_type (https://github.com/ruffle-rs/ruffle,
// MIT OR Apache-2.0, Copyright (c) 2018 Ruffle LLC), as SWFRecomp-CC runs it. The expected
// output is Ruffle's output.txt.
package
{

	
	public class T_Rf_function_type
	{

		public static function run():void
		{


function fn() {
}



trace("///fn is Function");
trace(fn is Function);

trace("///new Cls().method is Function");
trace(new Cls().method is Function);

trace("///Cls.static_method is Function");
trace(Cls.static_method is Function);
		}
	}


}
class Cls {
	public function method() {
		
	}
	
	public static function static_method() {
		
	}
}
