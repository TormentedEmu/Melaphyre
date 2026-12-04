#pragma once

#include "Melaphyre/Core/Application.h"

// Include this header in exactly one source file of an executable, next to the definition of
// Melaphyre::CreateApplication().
int main(int argc, char** argv)
{
	return Melaphyre::ApplicationMain(argc, argv);
}
