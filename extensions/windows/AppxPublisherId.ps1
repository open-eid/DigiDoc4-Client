# SPDX-FileCopyrightText: Estonian Information System Authority
# SPDX-License-Identifier: LGPL-2.1-or-later

# Prints the publisher ID part of an Appx package family name.
param(
    [Parameter(Mandatory = $true)]
    [string] $Publisher
)

$ErrorActionPreference = 'Stop'
# Windows hashes the UTF-16LE publisher, CMake's string(SHA256) would hash UTF-8
$hash = [Security.Cryptography.SHA256]::Create().ComputeHash([Text.Encoding]::Unicode.GetBytes($Publisher))
$bits = (-join ($hash[0..7] | ForEach-Object { [Convert]::ToString($_, 2).PadLeft(8, '0') })) + '0'
-join (0..12 | ForEach-Object { '0123456789abcdefghjkmnpqrstvwxyz'[[Convert]::ToInt32($bits.Substring($_ * 5, 5), 2)] })
