/* This file is part of the Spring engine (GPL v2 or later), see LICENSE.html */

#include "DirArchive.h"

#include <assert.h>
#include <nowide/fstream.hpp>

#include "System/FileSystem/DataDirsAccess.h"
#include "System/FileSystem/FileSystem.h"
#include "System/FileSystem/FileQueryFlags.h"
#include "System/Threading/ThreadPool.h"
#include "System/StringUtil.h"


CDirArchiveFactory::CDirArchiveFactory()
	: IArchiveFactory("sdd")
{
}

IArchive* CDirArchiveFactory::DoCreateArchive(const std::string& filePath) const
{
	return new CDirArchive(filePath);
}


CDirArchive::CDirArchive(const std::string& archiveName)
	: IArchive(archiveName)
	, dirName(archiveName + '/')
{
	{
		auto isOnSpinningDisk = FileSystem::IsPathOnSpinningDisk(archiveFile);
		// just a file, can MT
		parallelAccessNum = isOnSpinningDisk ? GetSpinningDiskParallelAccessNum() : ThreadPool::GetNumThreads();
		sem = std::make_unique<decltype(sem)::element_type>(parallelAccessNum);
	}

	const std::vector<std::string>& found = dataDirsAccess.FindFiles(dirName, "*", FileQueryFlags::RECURSE);

#ifdef HEADLESS_FAST
	files.reserve(found.size());
	lcNameIndex.reserve(found.size());
	const bool isAbsArchive = FileSystem::IsAbsolutePath(archiveName);
#endif

	for (const std::string& f: found) {
		// effectively stores the filename of f
		std::string origName(f, dirName.length());

		// all variables here will use forward slashes, no need for conversion
#ifdef HEADLESS_FAST
		// FindFiles on an absolute dirName already returns verified absolute file paths;
		// skip per-file LocateFile() which would re-stat every file in the archive.
		std::string rawFileName = isAbsArchive ? f : dataDirsAccess.LocateFile(dirName + origName);
#else
		std::string rawFileName = dataDirsAccess.LocateFile(dirName + origName);
#endif
		files.emplace_back(Files{origName, std::move(rawFileName), -1, 0});

		// convert to lowercase and store
		lcNameIndex[StringToLower(std::move(origName))] = static_cast<decltype(lcNameIndex)::value_type::second_type>(files.size() - 1);
	}
}


bool CDirArchive::GetFile(uint32_t fid, std::vector<std::uint8_t>& buffer)
{
	assert(IsFileId(fid));

	auto scopedSemAcq = AcquireSemaphoreScoped();

	nowide::ifstream ifs(files[fid].rawFileName, std::ios::in | std::ios::binary);

	if (ifs.bad() || !ifs.is_open())
		return false;

	ifs.seekg(0, std::ios_base::end);
	buffer.resize(ifs.tellg());
	ifs.seekg(0, std::ios_base::beg);
	ifs.clear();

	if (!buffer.empty())
		ifs.read((char*)&buffer[0], buffer.size());

	return true;
}

const std::string& CDirArchive::FileName(uint32_t fid) const
{
	return files[fid].fileName;
}

int32_t CDirArchive::FileSize(uint32_t fid) const
{
	assert(IsFileId(fid));
	auto& file = files[fid];

	// check if not cached
	if (file.size == -1) {
		file.size = FileSystem::GetFileSize(files[fid].rawFileName);
	}	

	return file.size;
}

IArchive::SFileInfo CDirArchive::FileInfo(uint32_t fid) const
{
	assert(IsFileId(fid));
	IArchive::SFileInfo fi;
	auto& file = files[fid];
	fi.fileName = file.fileName;

	// check if not cached, file.size and file.modTime are mutable
	if (auto ifs = (file.size == -1), ifm = (file.modTime == 0); ifs || ifm) {
		auto scopedSemAcq = AcquireSemaphoreScoped();
		if (ifs)
			file.size = FileSystem::GetFileSize(file.rawFileName);

		if (ifm)
			file.modTime = FileSystem::GetFileModificationTime(file.rawFileName);
	}

	fi.specialFileName = file.rawFileName;
	fi.size = file.size;
	fi.modTime = file.modTime;

	return fi;
}