/*
 *  Copyright (C) 2005-2018 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#pragma once

#include <string>

namespace XFILE
{
  namespace VIDEODATABASEDIRECTORY
  {

  enum class NodeType;

  class CQueryParams
  {
  public:
    CQueryParams();
    int GetContentType() const { return m_idContent; }
    int GetMovieId() const { return m_idMovie; }
    int GetYear() const { return m_idYear; }
    int GetGenreId() const { return m_idGenre; }
    int GetCountryId() const { return m_idCountry; }
    int GetActorId() const { return m_idActor; }
    int GetAlbumId() const { return m_idAlbum; }
    int GetDirectorId() const { return m_idDirector; }
    int GetTvShowId() const { return m_idShow; }
    int GetSeason() const { return m_idSeason; }
    int GetEpisodeId() const { return m_idEpisode; }
    int GetStudioId() const { return m_idStudio; }
    int GetMVideoId() const { return m_idMVideo; }
    int GetSetId() const { return m_idSet; }
    int GetTagId() const { return m_idTag; }
    int GetVideoVersionId() const { return m_idVideoVersion; }
    int GetVideoAssetType() const { return m_videoAssetType; }
    int GetVideoAssetId() const { return m_idVideoAsset; }

  protected:
    void SetQueryParam(NodeType NodeType, const std::string& strNodeName);

    friend class CDirectoryNode;

  private:
    int m_idContent;
    int m_idMovie;
    int m_idGenre;
    int m_idCountry;
    int m_idYear;
    int m_idActor;
    int m_idDirector;
    int m_idShow;
    int m_idSeason;
    int m_idEpisode;
    int m_idStudio;
    int m_idMVideo;
    int m_idAlbum;
    int m_idSet;
    int m_idTag;
    int m_idVideoVersion{-1};
    int m_videoAssetType{-1};
    int m_idVideoAsset{-1};
  };
  }
}
