-- Gives a weapon, gives one into the hand, and takes them all away again. scripts_test counts what reached the
-- game; a wrong return value here is a script error.
CreateThread(function()
	Wait(300)
	local ped = PlayerPedId()
	assert(GiveWeaponToPed(ped, 'WEAPONSPEC_PISTOL', 30) == true, 'give')
	assert(GiveWeaponToPed(ped, 'WEAPONSPEC_PISTOL', 30, false, true) == true, 'give into the hand')
	assert(RemoveAllPedWeapons(ped, true) == true, 'remove all')
	assert(RemoveAllPedWeapons(ped + 1) == false, 'remove from a ped that is not ours')
	print('weapons: all returned as expected')
end)
