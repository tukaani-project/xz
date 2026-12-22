// SPDX-License-Identifier: 0BSD

///////////////////////////////////////////////////////////////////////////////
//
/// \file       sandbox.c
/// \brief      Sandbox support
///
/// \note       When sandbox_init() is called, gettext hasn't been
///             initialized yet, and thus wrapping error messages
///             in _("...") is pointless in that function. In other
///             functions gettext can be used, but the only error message
///             we have is "Failed to enable the sandbox" which should
///             (almost) never occur. If it does occur anyway, leaving
///             the message untranslated can make it easier to find
///             bug reports about the issue.
//
//  Author:     Lasse Collin
//
///////////////////////////////////////////////////////////////////////////////

#include "private.h"


#ifndef ENABLE_SANDBOX

// Prevent an empty translation unit when no sandboxing is supported.
typedef int dummy;

#else

/// If the conditions for strict sandboxing (described in main())
/// have been met, sandbox_allow_strict() can be called to set this
/// variable to true.
static bool strict_sandbox_allowed = false;


extern void
sandbox_allow_strict(void)
{
	strict_sandbox_allowed = true;
	return;
}


// Denying new reads can prevent opening locale files. This *tries* to ensure
// that any auxiliary files that might be required are already open.
static void
preload_locale(void)
{
	const char dummy_str[] = "x";

	// Try to ensure that both libc and xz locale files have been
	// loaded when NLS is enabled.
	snprintf(NULL, 0, "%s%s", _(dummy_str), strerror(EINVAL));

	// Try to ensure that iconv data files needed for handling multibyte
	// characters have been loaded. This is needed at least with glibc.
	tuklib_mbstr_width(dummy_str, NULL);

	return;
}


static bool
prepare_for_strict_sandbox(void)
{
	if (!strict_sandbox_allowed)
		return false;

	preload_locale();
	return true;
}

#endif


#if defined(HAVE_PLEDGE)

///////////////
// pledge(2) //
///////////////

#include <unistd.h>


extern void
sandbox_init(void)
{
	if (pledge("stdio rpath wpath cpath fattr", ""))
		message_fatal("Failed to enable the sandbox");

	return;
}


extern void
sandbox_enable_read_only(void)
{
	// We will be opening files for reading but
	// won't create or remove any files.
	if (pledge("stdio rpath", ""))
		message_fatal("Failed to enable the sandbox");

	return;
}


extern void
sandbox_enable_strict_if_allowed(int src_fd lzma_attribute((__unused__)),
		int pipe_event_fd lzma_attribute((__unused__)),
		int pipe_write_fd lzma_attribute((__unused__)))
{
	if (!prepare_for_strict_sandbox())
		return;

	// All files that need to be opened have already been opened.
	if (pledge("stdio", ""))
		message_fatal("Failed to enable the sandbox");

	return;
}


#elif defined(HAVE_LINUX_LANDLOCK)

//////////////
// Landlock //
//////////////

#include "my_landlock.h"
#include <fcntl.h>
#include <libgen.h>


static const char *single_file;


extern void
sandbox_allow_single_file(const char *src_name)
{
	single_file = src_name;
	return;
}


// Leave required_rights unrestricted, or allow them only under the
// parent directory of src_name. Return true on error.
static bool
apply_landlock(uint64_t required_rights, const char *src_name, bool sync_threads)
{
	// Initialize the ruleset to forbid all actions that the available
	// Landlock ABI version supports. Return if Landlock isn't supported
	// at all.
	struct landlock_ruleset_attr attr;
	const int abi = my_landlock_ruleset_attr_forbid_all(&attr);
	if (abi == -1)
		return false;

	// Builds without path rules can still forbid new file reads.
#if !defined(SYS_landlock_add_rule) || !defined(O_PATH)
	src_name = NULL;
#endif
	if (src_name == NULL)
		attr.handled_access_fs &= ~required_rights;

	// Create the ruleset in the kernel. This shouldn't fail.
	const int ruleset_fd = my_landlock_create_ruleset(
			&attr, sizeof(attr), 0);
	if (ruleset_fd < 0)
		return true;

	bool error = false;
#if defined(SYS_landlock_add_rule) && defined(O_PATH)
	if (src_name != NULL) {
		// suffix_set() rejects directory separators. O_PATH doesn't
		// require read permission on the directory with --no-sync.
		char *buf = xstrdup(src_name);
		const int dir_fd = open(dirname(buf), O_PATH | O_DIRECTORY);
		free(buf);

		if (dir_fd < 0) {
			error = true;
		} else {
			error = my_landlock_add_path(ruleset_fd, dir_fd,
					required_rights) != 0;
			(void)close(dir_fd);
		}
	}
#endif

	// The first layer for a single file precedes coder initialization.
	// For the later layer, include existing threads when supported.
	const uint32_t flags = sync_threads && abi >= 8
			? LANDLOCK_RESTRICT_SELF_TSYNC : 0;
	if (!error)
		error = my_landlock_restrict_self(ruleset_fd, flags) != 0;

	(void)close(ruleset_fd);
	return error;
}


static void
enable_landlock(uint64_t required_rights)
{
	if (apply_landlock(required_rights, NULL, false))
		message_fatal("Failed to enable the sandbox");

	return;
}


extern void
sandbox_init(void)
{
	// Prevent the process from gaining new privileges. This must be done
	// before landlock_restrict_self(2) but since we will never need new
	// privileges, this call can be done here already.
	//
	// This is supported since Linux 3.5. Ignore the return value to
	// keep compatibility with old kernels. landlock_restrict_self(2)
	// will fail if the no_new_privs attribute isn't set, thus if prctl()
	// fails here the error will still be detected when it matters.
	(void)prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0);

	// These are all in ABI version 1 already. We don't need truncate
	// rights because files are created with open() using O_EXCL and
	// without O_TRUNC.
	//
	// LANDLOCK_ACCESS_FS_READ_DIR is required to synchronize the
	// directory before removing the source file.
	//
	// LANDLOCK_ACCESS_FS_READ_DIR is also helpful to show a clear error
	// message if xz is given a directory name. Without this permission
	// the message would be "Permission denied" but with this permission
	// it's "Is a directory, skipping". It could be worked around with
	// stat()/lstat() but just giving this permission is simpler and
	// shouldn't make the sandbox much weaker in practice.
	const uint64_t required_rights
			= LANDLOCK_ACCESS_FS_WRITE_FILE
			| LANDLOCK_ACCESS_FS_READ_FILE
			| LANDLOCK_ACCESS_FS_READ_DIR
			| LANDLOCK_ACCESS_FS_REMOVE_FILE
			| LANDLOCK_ACCESS_FS_MAKE_REG;

	enable_landlock(required_rights);
	return;
}


extern void
sandbox_enable_read_only(void)
{
	// We will be opening files for reading but
	// won't create or remove any files.
	const uint64_t required_rights
			= LANDLOCK_ACCESS_FS_READ_FILE
			| LANDLOCK_ACCESS_FS_READ_DIR;
	enable_landlock(required_rights);
	return;
}


extern void
sandbox_enable_strict_if_allowed(int src_fd lzma_attribute((__unused__)),
		int pipe_event_fd lzma_attribute((__unused__)),
		int pipe_write_fd lzma_attribute((__unused__)))
{
	if (single_file != NULL) {
		// The input is already open. Limit output creation, --force,
		// directory syncing, and cleanup before reading any data.
		preload_locale();
		uint64_t rights = LANDLOCK_ACCESS_FS_WRITE_FILE
				| LANDLOCK_ACCESS_FS_MAKE_REG
				| LANDLOCK_ACCESS_FS_REMOVE_FILE;
		if (opt_synchronous)
			rights |= LANDLOCK_ACCESS_FS_READ_DIR;

		if (apply_landlock(rights, single_file, false))
			message_fatal("Failed to enable the sandbox");

		return;
	}

	if (!prepare_for_strict_sandbox())
		return;

	// Allow all restrictions that the kernel supports with the
	// highest Landlock ABI version that the kernel or xz supports.
	//
	// NOTE: LANDLOCK_ACCESS_FS_READ_DIR isn't needed here because
	// the only input file has already been opened.
	enable_landlock(0);
	return;
}


extern bool
sandbox_after_open_dest(void)
{
	// The file descriptors needed for I/O and syncing are open. Only
	// successful input removal and failed output cleanup still need
	// unlink(). The previous directory restriction remains in force.
	if (single_file != NULL && apply_landlock(
			LANDLOCK_ACCESS_FS_REMOVE_FILE, NULL, true)) {
		message_error("Failed to enable the sandbox");
		return true;
	}

	return false;
}


#elif defined(HAVE_CAP_RIGHTS_LIMIT)

//////////////
// Capsicum //
//////////////

#include <sys/capsicum.h>


extern void
sandbox_init(void)
{
	// Nothing to do.
	return;
}


extern void
sandbox_enable_read_only(void)
{
	// Nothing to do.
	return;
}


extern void
sandbox_enable_strict_if_allowed(
		int src_fd, int pipe_event_fd, int pipe_write_fd)
{
	if (!prepare_for_strict_sandbox())
		return;

	// Capsicum needs FreeBSD 10.2 or later.
	cap_rights_t rights;

	if (cap_enter())
		goto error;

	if (cap_rights_limit(src_fd, cap_rights_init(&rights,
			CAP_EVENT, CAP_FCNTL, CAP_LOOKUP, CAP_READ, CAP_SEEK)))
		goto error;

	// If not reading from stdin, remove all capabilities from it.
	if (src_fd != STDIN_FILENO && cap_rights_limit(
			STDIN_FILENO, cap_rights_init(&rights)))
		goto error;

	if (cap_rights_limit(STDOUT_FILENO, cap_rights_init(&rights,
			CAP_EVENT, CAP_FCNTL, CAP_FSTAT, CAP_LOOKUP,
			CAP_WRITE, CAP_SEEK)))
		goto error;

	if (cap_rights_limit(STDERR_FILENO, cap_rights_init(&rights,
			CAP_WRITE)))
		goto error;

	if (cap_rights_limit(pipe_event_fd, cap_rights_init(&rights,
			CAP_EVENT)))
		goto error;

	if (cap_rights_limit(pipe_write_fd, cap_rights_init(&rights,
			CAP_WRITE)))
		goto error;

	return;

error:
	// If a kernel is configured without capability mode support or
	// used in an emulator that does not implement the capability
	// system calls, then the Capsicum system calls will fail and set
	// errno to ENOSYS. In that case xz will silently run without
	// the sandbox.
	if (errno == ENOSYS)
		return;

	message_fatal("Failed to enable the sandbox");
}

#endif
