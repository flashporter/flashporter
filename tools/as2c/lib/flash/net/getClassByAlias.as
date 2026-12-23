// flash.net.getClassByAlias: the class registerClassAlias gave this name; none: ReferenceError #1014, as in Flash (T_SaveAlias)
package flash.net
{
	public function getClassByAlias(aliasName:String):Class
	{
		var found:* = SharedObject.aliases[aliasName];
		if (found == null)
			throw new ReferenceError("Error #1014: Class " + aliasName + " could not be found.", 1014);
		return found as Class;
	}
}
