// This file is part of Notepad++ project
// Copyright (C)2021 Don HO <don.h@free.fr>

// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// at your option any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with this program.  If not, see <https://www.gnu.org/licenses/>.


#include "VerticalFileSwitcher.h"

#include <windows.h>

#include <commctrl.h>
#include <shlwapi.h>
#include <windowsx.h>

#include <algorithm>
#include <string>

#include "Buffer.h"
#include "DockingDlgInterface.h"
#include "Notepad_plus_msgs.h"
#include "NppConstants.h"
#include "NppDarkMode.h"
#include "Parameters.h"
#include "TaskListDlg.h"
#include "VerticalFileSwitcherListView.h"
#include "VerticalFileSwitcher_rc.h"
#include "dockingResource.h"
#include "dpiManagerV2.h"
#include "localization.h"
#include "menuCmdID.h"
#include "resource.h"

enum VFSLstMenuItemId
{
	CLMNEXT_ID = 1,
	CLMNPATH_ID,
	SEP_POS,
	LVGROUPS_ID
};

COLORREF VerticalFileSwitcher::_bgColor = 0xFFFFFF;

static int CALLBACK ListViewCompareProc(LPARAM lParam1, LPARAM lParam2, LPARAM lParamSort)
{
	const sortCompareData* sortData = reinterpret_cast<sortCompareData*>(lParamSort);
	wchar_t str1[MAX_PATH] = { '\0' };
	wchar_t str2[MAX_PATH] = { '\0' };

	ListView_GetItemText(sortData->hListView, lParam1, sortData->columnIndex, str1, sizeof(str1));
	ListView_GetItemText(sortData->hListView, lParam2, sortData->columnIndex, str2, sizeof(str2));

	int result = lstrcmp(str1, str2);

	if (sortData->sortDirection == SortDirection::UP)
		return result;

	return (0 - result);
}

LRESULT CALLBACK VerticalFileSwitcher::ListViewParentNotifyProc(
	HWND hWnd,
	UINT uMsg,
	WPARAM wParam,
	LPARAM lParam,
	UINT_PTR uIdSubclass,
	[[maybe_unused]] DWORD_PTR dwRefData
)
{
	switch (uMsg)
	{
		case WM_NCDESTROY:
		{
			::RemoveWindowSubclass(hWnd, VerticalFileSwitcher::ListViewParentNotifyProc, uIdSubclass);
			break;
		}

		case WM_MBUTTONUP:
		{
			// Redirect the message to parent
			::SendMessage(::GetParent(hWnd), WM_PARENTNOTIFY, WM_MBUTTONUP, lParam);
			return 0;
		}

		default:
			break;
	}
	return ::DefSubclassProc(hWnd, uMsg, wParam, lParam);
}

void VerticalFileSwitcher::startColumnSort()
{
	// reset sorting if exts column was just disabled
	HWND colHeader = reinterpret_cast<HWND>(SendMessage(_fileListView.getHSelf(), LVM_GETHEADER, 0, 0));
	const auto columnCount = static_cast<int>(SendMessage(colHeader, HDM_GETITEMCOUNT, 0, 0));
	if (_lastSortingColumn >= columnCount)
	{
		_lastSortingColumn = 0;
		_lastSortingDirection = SortDirection::NONE;
	}

	if (_lastSortingDirection != SortDirection::NONE)
	{
		sortCompareData sortData = {_fileListView.getHSelf(), _lastSortingColumn, _lastSortingDirection};
		ListView_SortItemsEx(_fileListView.getHSelf(), ListViewCompareProc, reinterpret_cast<LPARAM>(&sortData));
	}
	
	updateHeaderArrow();
}

LRESULT VerticalFileSwitcher::listViewNotifyCustomDraw(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam, const VerticalFileSwitcherListView& flv)
{
	auto lplvcd = reinterpret_cast<LPNMLVCUSTOMDRAW>(lParam);

	switch (lplvcd->nmcd.dwDrawStage)
	{
		case CDDS_PREPAINT:
		{
			if ((lplvcd->dwItemType == LVCDI_GROUP) && NppDarkMode::isThemeDark())
			{
				RECT rcHeader{};
				ListView_GetGroupRect(lplvcd->nmcd.hdr.hwndFrom, lplvcd->nmcd.dwItemSpec, LVGGR_HEADER, &rcHeader);

				const auto oldClr = ::SetDCBrushColor(lplvcd->nmcd.hdc, VerticalFileSwitcher::_bgColor);
				::FillRect(lplvcd->nmcd.hdc, &rcHeader, static_cast<HBRUSH>(::GetStockObject(DC_BRUSH)));
				::SetDCBrushColor(lplvcd->nmcd.hdc, oldClr);
			}
			return CDRF_NOTIFYITEMDRAW;
		}

		case CDDS_ITEMPREPAINT:
		{
			const HWND hList = lplvcd->nmcd.hdr.hwndFrom;
			const RECT& rcRow = lplvcd->nmcd.rc;

			const bool isThemeDark = NppDarkMode::isThemeDark();
			const bool isSelected = ListView_GetItemState(hList, lplvcd->nmcd.dwItemSpec, LVIS_SELECTED) == LVIS_SELECTED;
			const bool isHot = (lplvcd->nmcd.uItemState & CDIS_HOT) == CDIS_HOT;

			const int colorID = flv.getDocColor(lplvcd->nmcd.dwItemSpec);

			COLORREF bgColor = 0xFFFFFF;
			bool applyColor = false;

			if (colorID != -1)
			{
				bgColor = NppParameters::getInstance().getIndividualTabColor(colorID, isThemeDark, false);
				applyColor = true;
			}
			else if (isThemeDark && (isSelected || isHot))
			{
				bgColor = isSelected ? NppDarkMode::getCtrlBackgroundColor() : NppDarkMode::getHotBackgroundColor();
				applyColor = true;
			}

			if (applyColor)
			{
				if (isThemeDark)
				{
					lplvcd->clrText = NppDarkMode::getTextColor();
				}

				lplvcd->clrTextBk = bgColor;

				const auto oldClr = ::SetDCBrushColor(lplvcd->nmcd.hdc, bgColor);
				const auto hBrush = static_cast<HBRUSH>(::GetStockObject(DC_BRUSH));

				const HWND hHeader = ListView_GetHeader(hList);
				const int nCol = Header_GetItemCount(hHeader);

				const LONG paddingLeft = isThemeDark ? 1 : 0;
				const LONG paddingRight = isThemeDark ? 2 : 1;

				RECT rcSubitem{
					rcRow.left
					, rcRow.top
					, rcRow.left + ListView_GetColumnWidth(hList, 0) - paddingRight
					, rcRow.bottom
				};
				::FillRect(lplvcd->nmcd.hdc, &rcSubitem, hBrush);

				for (int i = 1; i < nCol; ++i)
				{
					if (Header_GetItemRect(hHeader, i, &rcSubitem) == FALSE)
					{
						continue;
					}

					::MapWindowPoints(hHeader, hList, reinterpret_cast<POINT*>(&rcSubitem), 2);
					rcSubitem.top = rcRow.top;
					rcSubitem.bottom = rcRow.bottom;

					rcSubitem.left -= paddingLeft;
					rcSubitem.right -= paddingRight;
					::FillRect(lplvcd->nmcd.hdc, &rcSubitem, hBrush);
				}

				::SetDCBrushColor(lplvcd->nmcd.hdc, oldClr);
			}

			if (isSelected)
			{
				::DrawFocusRect(lplvcd->nmcd.hdc, &rcRow);
			}
			else if (isHot)
			{
				::FrameRect(lplvcd->nmcd.hdc, &rcRow, isThemeDark ? NppDarkMode::getHotEdgeBrush() : ::GetSysColorBrush(COLOR_WINDOWTEXT));
			}

			return CDRF_DODEFAULT;
		}

		default:
			break;
	}
	return ::DefSubclassProc(hWnd, uMsg, wParam, lParam);
}

LRESULT CALLBACK VerticalFileSwitcher::FileSwitcherNotifySubclass(
	HWND hWnd,
	UINT uMsg,
	WPARAM wParam,
	LPARAM lParam,
	UINT_PTR uIdSubclass,
	DWORD_PTR dwRefData
)
{
	const VerticalFileSwitcher* vfs = reinterpret_cast<VerticalFileSwitcher*>(dwRefData);

	switch (uMsg)
	{
		case WM_NCDESTROY:
		{
			::RemoveWindowSubclass(hWnd, VerticalFileSwitcher::FileSwitcherNotifySubclass, uIdSubclass);
			break;
		}

		case WM_NOTIFY:
		{
			auto nmhdr = reinterpret_cast<LPNMHDR>(lParam);
			switch (nmhdr->code)
			{
				case NM_CUSTOMDRAW:
				{
					if (nmhdr->idFrom == IDC_LIST_DOCLIST)
					{
						return VerticalFileSwitcher::listViewNotifyCustomDraw(hWnd, uMsg, wParam, lParam, vfs->_fileListView);
					}
					break;
				}
			}
			break;
		}
	}
	return DefSubclassProc(hWnd, uMsg, wParam, lParam);
}

void VerticalFileSwitcher::setBackgroundColor(COLORREF bgColour)
{
	_fileListView.setBackgroundColor(bgColour);

	auto r = GetRValue(bgColour);
	auto g = GetGValue(bgColour);
	auto b = GetBValue(bgColour);

	NppParameters& nppParam = NppParameters::getInstance();
	if ((nppParam.getNppGUI()._tabStatus & TAB_ALTICONS) == 0 && NppDarkMode::isEnabled())
	{
		static constexpr double lightnessThreshold = 50.0 - 3.0;
		setImageList((NppDarkMode::calculatePerceivedLightness(bgColour) < lightnessThreshold)
			!= (NppDarkMode::calculatePerceivedLightness(_bgColor) < lightnessThreshold));
	}

	static constexpr int luminenceIncrementBy = 333; // 33.3 %

	// main color is blue
	// but difference must be high
	// can have similar blue color as header
	static constexpr int difference = 12;
	const auto bAdjusted = static_cast<BYTE>(std::max<int>(0, static_cast<int>(b) - difference));
	if (bAdjusted > r && bAdjusted > g)
	{
		// using values from NppDarkMode.cpp
		// from double calculatePerceivedLighness(COLORREF c)
		// double luminance = 0.2126 * r + 0.7152 * g + 0.0722 * b;
		// values multiplied by 1024 and then shift result by 10 - "fake" divide by 1024
		// for performance
		const auto grayscale = static_cast<BYTE>((r * 218 + g * 732 + b * 74) >> 10);
		_bgColor = ::ColorAdjustLuma(RGB(grayscale, grayscale, grayscale), luminenceIncrementBy, TRUE);
	}
	else
	{
		_bgColor = ::ColorAdjustLuma(bgColour, luminenceIncrementBy, TRUE);
	}
}

bool VerticalFileSwitcher::setImageList(bool changeIconSet)
{
	static constexpr std::array lightIcoIDs{ IDI_SAVED_ICON, IDI_UNSAVED_ICON, IDI_READONLY_ICON, IDI_READONLYSYS_ICON, IDI_MONITORING_ICON };
	static constexpr std::array darkIcoIDs{ IDI_SAVED_DM_ICON, IDI_UNSAVED_DM_ICON, IDI_READONLY_DM_ICON, IDI_READONLYSYS_DM_ICON, IDI_MONITORING_DM_ICON };
	static constexpr std::array altIcoIDs{ IDI_SAVED_ALT_ICON, IDI_UNSAVED_ALT_ICON, IDI_READONLY_ALT_ICON, IDI_READONLYSYS_ALT_ICON, IDI_MONITORING_ICON };

	auto getImageIds = [&]()
	{
		NppParameters& nppParam = NppParameters::getInstance();
		if ((nppParam.getNppGUI()._tabStatus & TAB_ALTICONS) != 0)
		{
			return &altIcoIDs;
		}

		if (NppDarkMode::isEnabled() && NppDarkMode::isThemeDark())
		{
			return &darkIcoIDs;
		}

		return &lightIcoIDs;
	};

	const int nbImage = static_cast<int>(lightIcoIDs.size());

	const int imgSize = g_TabIconSize;
	const int dpiImgSize = DPIManagerV2::scale(imgSize, _hSelf);

	if (_hImaLst != nullptr)
	{
		int prevImageSize = 0;
		::ImageList_GetIconSize(_hImaLst, &prevImageSize, nullptr);
		if (prevImageSize == dpiImgSize && !changeIconSet)
		{
			return false;
		}
	}

	HIMAGELIST hImgLstNew = ::ImageList_Create(dpiImgSize, dpiImgSize, ILC_COLOR32 | ILC_MASK, nbImage, 0);
	if (hImgLstNew == nullptr)
	{
		return false;
	}

	for (const int id : *getImageIds())
	{
		HICON hIcon = nullptr;
		DPIManagerV2::loadIcon(_hInst, MAKEINTRESOURCE(id), dpiImgSize, dpiImgSize, &hIcon, LR_LOADMAP3DCOLORS | LR_LOADTRANSPARENT);

		if (hIcon == nullptr)
		{
			::ImageList_Destroy(hImgLstNew);
			return false;
		}

		const int icoIdx = ::ImageList_AddIcon(hImgLstNew, hIcon);
		::DestroyIcon(hIcon);
		if (icoIdx == -1)
		{
			::ImageList_Destroy(hImgLstNew);
			return false;
		}
	}

	HIMAGELIST hImgLstOld = _fileListView.setImageList(hImgLstNew);
	_hImaLst = hImgLstNew;

	if (hImgLstOld != nullptr && hImgLstOld != hImgLstNew)
	{
		::ImageList_Destroy(hImgLstOld);
	}

	return true;
}

intptr_t CALLBACK VerticalFileSwitcher::run_dlgProc(UINT message, WPARAM wParam, LPARAM lParam)
{
	switch (message)
	{
		case WM_INITDIALOG:
		{
			VerticalFileSwitcher::initPopupMenus();

			_hSearchEdit = ::GetDlgItem(_hSelf, IDC_EDIT_DOCLIST_SEARCH);
			if (_hSearchEdit != nullptr)
			{
	setFontForChild(_hSearchEdit);
	::SendMessage(_hSearchEdit, EM_SETCUEBANNER, TRUE, (LPARAM)L"Type to filter...");
			}

			_fileListView.init(_hInst, _hSelf, IDC_LIST_DOCLIST, _hImaLst);
			setFontForChild(_fileListView.getHSelf());
			_fileListView.initList();
			_fileListView.display();

			::SetWindowSubclass(_hSelf, VerticalFileSwitcher::FileSwitcherNotifySubclass, static_cast<UINT_PTR>(SubclassID::first), reinterpret_cast<DWORD_PTR>(this));
			::SetWindowSubclass(_fileListView.getHSelf(), VerticalFileSwitcher::ListViewParentNotifyProc, static_cast<UINT_PTR>(SubclassID::first), 0);

			NppDarkMode::autoSubclassAndThemeChildControls(_hSelf);

			RECT rc{};
			::GetClientRect(_hSelf, &rc);
			layoutControls(rc.right - rc.left, rc.bottom - rc.top);

			return TRUE;
		}

		case NPPM_INTERNAL_REFRESHDARKMODE:
		{
			_fileListView.setDarkTheme();
			NppDarkMode::autoThemeChildControls(_hSelf);
			return TRUE;
		}

		// Different from WM_MBUTTONDOWN, WM_MBUTTONUP message is not sent to parent hwnd by WIN32 API
		// So we subclass listview to redirect WM_MBUTTONUP via WM_PARENTNOTIFY (as WM_MBUTTONDOWN)
		case WM_PARENTNOTIFY:
		{
			switch (wParam)
			{
				case WM_MBUTTONUP:
				{
					// Get item ID under cursor
					LVHITTESTINFO hitInfo{};
					hitInfo.pt.x = GET_X_LPARAM(lParam);
					hitInfo.pt.y = GET_Y_LPARAM(lParam);

					ListView_HitTest(_fileListView.getHSelf(), &hitInfo);
			
					if (hitInfo.iItem != -1)
					{
						// Get the actual item info from the ID
						auto odi = _fileListView.getOpenedDocInfo(static_cast<size_t>(hitInfo.iItem));

						// Close the document
						closeDoc(odi);

						return TRUE;
					}
				}
			}

			break;
		}


		case WM_TIMER:
		{
			if (wParam != dragScrollTimerId)
				break;

			if (_isDragging)
				scrollWhileDragging();
			else
				::KillTimer(_hSelf, dragScrollTimerId);
			return TRUE;
		}

		case WM_MOUSEMOVE:
		{
			if (!_isDragging)
				break;

			const HWND hList = _fileListView.getHSelf();
			const POINT mousePoint{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };

			POINT listPoint = mousePoint;
			::ClientToScreen(getHSelf(), &listPoint);
			::ScreenToClient(hList, &listPoint);
			RECT listRect{};
			::GetClientRect(hList, &listRect);
			const int target = ::PtInRect(&listRect, listPoint) ? getDropTarget(listPoint) : -1;

			_isOverGroupHeader = target == dropOnGroupHeader;
			ListView_SetItemState(hList, -1, 0, LVIS_DROPHILITED);
			if (target >= 0)
				ListView_SetItemState(hList, target, LVIS_DROPHILITED, LVIS_DROPHILITED);
			::SetCursor(::LoadCursor(_hInst, MAKEINTRESOURCE(target != -1 ? IDC_DRAG_TAB : IDC_DRAG_INTERDIT_TAB)));
			return TRUE;
		}

		case WM_LBUTTONUP:
		{
			if (!_isDragging)
				break;

			_isDragging = false;
			::ReleaseCapture();
			::SetCursor(::LoadCursor(NULL, IDC_ARROW));

			const HWND hList = _fileListView.getHSelf();
			const int target = ListView_GetNextItem(hList, -1, LVIS_DROPHILITED);
			ListView_SetItemState(hList, -1, 0, LVIS_DROPHILITED);
			if (_isOverGroupHeader)
				performDocDrop(dropOnGroupHeader);
			else if (target != -1)
				performDocDrop(target);
			_isOverGroupHeader = false;
			return TRUE;
		}

		case WM_CAPTURECHANGED:
		{
			if (!_isDragging)
				break;

			_isDragging = false;
			ListView_SetItemState(_fileListView.getHSelf(), -1, 0, LVIS_DROPHILITED);
			::SetCursor(::LoadCursor(NULL, IDC_ARROW));
			return TRUE;
		}

		case WM_NOTIFY:
		{
			switch (reinterpret_cast<LPNMHDR>(lParam)->code)
			{
				case DMN_CLOSE:
				{
					::SendMessage(_hParent, WM_COMMAND, IDM_VIEW_DOCLIST, 0);
					return TRUE;
				}

				case NM_DBLCLK:
				{
					const auto lpnmitem = reinterpret_cast<LPNMITEMACTIVATE>(lParam);
					int i = lpnmitem->iItem;
					if (i == -1)
					{
						::SendMessage(_hParent, WM_COMMAND, IDM_FILE_NEW, 0);
					}
					return TRUE;
				}

				case LVN_BEGINDRAG:
				{
					if (_lastSortingDirection != SortDirection::NONE || nbSelectedFiles() == 0)
						return TRUE;

					const auto pnmlv = reinterpret_cast<LPNMLISTVIEW>(lParam);
					const OpenedDocInfo* anchorOdi = _fileListView.getOpenedDocInfo(static_cast<size_t>(pnmlv->iItem));
					_dragAnchorBufID = static_cast<BufferID>(anchorOdi->_bufID);
					_dragAnchorView = anchorOdi->_iView;

					::SetCapture(getHSelf());
					_isDragging = true;
					::SetTimer(_hSelf, dragScrollTimerId, 100, nullptr);
					::SetCursor(::LoadCursor(_hInst, MAKEINTRESOURCE(IDC_DRAG_TAB)));
					return TRUE;
				}

				case NM_CLICK:
				{
					if (::GetKeyState(VK_CONTROL) < 0 || ::GetKeyState(VK_SHIFT) < 0)
						return TRUE;

					const auto lpnmitem = reinterpret_cast<LPNMITEMACTIVATE>(lParam);
					int nbItem = ListView_GetItemCount(_fileListView.getHSelf());
					int i = lpnmitem->iItem;
					if (i == -1 || i >= nbItem)
						return TRUE;

					auto odi = _fileListView.getOpenedDocInfo(static_cast<size_t>(i));
					activateDoc(odi);
					return TRUE;
				}

				case NM_RCLICK :
				{
					// Switch to the right document
					const auto lpnmitem = reinterpret_cast<LPNMITEMACTIVATE>(lParam);

					if (lpnmitem->hdr.hwndFrom != _fileListView.getHSelf())
					{
						colHeaderRClick = true;
						return TRUE;
					}

					int nbItem = ListView_GetItemCount(_fileListView.getHSelf());

					if (nbSelectedFiles() == 1)
					{
						int i = lpnmitem->iItem;
						if (i == -1 || i >= nbItem)
							return TRUE;

						auto odi = _fileListView.getOpenedDocInfo(static_cast<size_t>(i));
						activateDoc(odi);
					}

					if (nbSelectedFiles() >= 1)
					{
						// Redirect NM_RCLICK message to Notepad_plus handle
						NMHDR nmhdr{};
						nmhdr.code = reinterpret_cast<LPNMHDR>(lParam)->code; //NM_RCLICK
						nmhdr.hwndFrom = _hSelf;
						nmhdr.idFrom = ::GetDlgCtrlID(nmhdr.hwndFrom);
						::SendMessage(_hParent, WM_NOTIFY, nmhdr.idFrom, reinterpret_cast<LPARAM>(&nmhdr));
					}
					return TRUE;
				}

				case LVN_GETINFOTIP:
				{
					const auto pGetInfoTip = reinterpret_cast<LPNMLVGETINFOTIP>(lParam);
					int i = pGetInfoTip->iItem;
					if (i == -1)
						return TRUE;
					std::wstring fn = getFullFilePath(static_cast<size_t>(i));
					lstrcpyn(pGetInfoTip->pszText, fn.c_str(), pGetInfoTip->cchTextMax);
					return TRUE;
				}

				case LVN_COLUMNCLICK:
				{
					const auto pnmLV = reinterpret_cast<LPNMLISTVIEW>(lParam);
					_lastSortingDirection = setHeaderOrder(pnmLV->iSubItem);
					_lastSortingColumn = pnmLV->iSubItem;
					if (_lastSortingDirection != SortDirection::NONE)
					{
						startColumnSort();
					}
					else
					{
						_fileListView.reload();
						updateHeaderArrow();
					}
					return TRUE;
				}
				case HDN_DIVIDERDBLCLICK:
				case HDN_ENDTRACK:
				{
					NppParameters& nppParams = NppParameters::getInstance();
					NativeLangSpeaker* pNativeSpeaker = nppParams.getNativeLangSpeaker();
					
					const auto test = reinterpret_cast<LPNMHEADERW>(lParam);
					HWND hwndHD = ListView_GetHeader(_fileListView.getHSelf());
					wchar_t HDtext[MAX_PATH] = { '\0' };
					HDITEM hdi = {};
					hdi.mask = HDI_TEXT | HDI_WIDTH;
					hdi.pszText = HDtext;
					hdi.cchTextMax = MAX_PATH;
					Header_GetItem(hwndHD, test->iItem, &hdi);

					// storing column width data
					if (hdi.pszText == pNativeSpeaker->getAttrNameStr(L"Ext.", FS_ROOTNODE, FS_CLMNEXT))
						nppParams.getNppGUI()._fileSwitcherExtWidth = _dpiManager.unscale(hdi.cxy);
					else if (hdi.pszText == pNativeSpeaker->getAttrNameStr(L"Path", FS_ROOTNODE, FS_CLMNPATH))
						nppParams.getNppGUI()._fileSwitcherPathWidth = _dpiManager.unscale(hdi.cxy);

					return TRUE;
				}
				case LVN_KEYDOWN:
				{
					switch (reinterpret_cast<LPNMLVKEYDOWN>(lParam)->wVKey)
					{
						case VK_RETURN:
						{
							int i = ListView_GetSelectionMark(_fileListView.getHSelf());
							if (i == -1)
								return TRUE;

							auto odi = _fileListView.getOpenedDocInfo(static_cast<size_t>(i));
							activateDoc(odi);
							return TRUE;
						}
						default:
							break;
					}
				}
				break;

				default:
					break;
			}
		}
		return TRUE;

		case WM_SIZE:
		{
			const int width = LOWORD(lParam);
			const int height = HIWORD(lParam);
			layoutControls(width, height);
			break;
		}

		case WM_CONTEXTMENU:
		{
			if (nbSelectedFiles() == 0 || colHeaderRClick)
			{
				::TrackPopupMenu(_hGlobalMenu, 
					NppParameters::getInstance().getNativeLangSpeaker()->isRTL() ? TPM_RIGHTALIGN | TPM_LAYOUTRTL : TPM_LEFTALIGN,
					GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam), 0, _hSelf, NULL);
				colHeaderRClick = false;
			}
			return TRUE;
		}

		case WM_COMMAND:
		{
			if (_hSearchEdit != nullptr && (HWND)lParam == _hSearchEdit && HIWORD(wParam) == EN_CHANGE)
			{
	const int len = ::GetWindowTextLengthW(_hSearchEdit);
	std::wstring searchText;
	if (len > 0)
	{
	 searchText.resize(static_cast<size_t>(len), L'\0');
	 ::GetWindowTextW(_hSearchEdit, searchText.data(), static_cast<int>(searchText.size() + 1));
	}
	_fileListView.setFilter(searchText);
	return TRUE;
			}
			popupMenuCmd(LOWORD(wParam));
			break;
		}

		case WM_DESTROY:
		{
			_fileListView.destroy();
			::DestroyMenu(_hGlobalMenu);
			if (_hImaLst != nullptr)
			{
				::ImageList_Destroy(_hImaLst);
				_hImaLst = nullptr;
			}
			break;
		}

		default:
			break;
	}
	return DockingDlgInterface::run_dlgProc(message, wParam, lParam);
}

void VerticalFileSwitcher::layoutControls(int width, int height)
{
	int listLeft = 0;
	int listTop = 0;
	int listWidth = width;
	int listHeight = height;

	if (_hSearchEdit != nullptr)
	{
		const int margin = DPIManagerV2::scale(4, _hSelf);
		const int editHeight = DPIManagerV2::scale(20, _hSelf);
		::SetWindowPos(_hSearchEdit, nullptr, margin, margin, width - 2 * margin, editHeight, SWP_NOZORDER | SWP_NOACTIVATE);

		listLeft = margin;
		listTop = margin + editHeight + margin;
		listWidth = width - 2 * margin;
		listHeight = height - listTop - margin;
	}

	if (listWidth < 0)
		listWidth = 0;
	if (listHeight < 0)
		listHeight = 0;

	_fileListView.reSizeToWH(listLeft, listTop, listWidth, listHeight);
}

void VerticalFileSwitcher::initPopupMenus()
{
	NativeLangSpeaker* pNativeSpeaker = NppParameters::getInstance().getNativeLangSpeaker();
	const NppGUI& nppGUI = NppParameters::getInstance().getNppGUI();

	std::wstring extStr = pNativeSpeaker->getAttrNameStr(L"Ext.", FS_ROOTNODE, FS_CLMNEXT);
	std::wstring pathStr = pNativeSpeaker->getAttrNameStr(L"Path", FS_ROOTNODE, FS_CLMNPATH);
	std::wstring groupStr = pNativeSpeaker->getAttrNameStr(L"Group by View", FS_ROOTNODE, FS_LVGROUPS);

	_hGlobalMenu = ::CreatePopupMenu();
	::InsertMenu(_hGlobalMenu, CLMNEXT_ID, MF_BYCOMMAND | MF_STRING, CLMNEXT_ID, extStr.c_str());
	::InsertMenu(_hGlobalMenu, CLMNPATH_ID, MF_BYCOMMAND | MF_STRING, CLMNPATH_ID, pathStr.c_str());
	::InsertMenu(_hGlobalMenu, SEP_POS, MF_BYCOMMAND | MF_SEPARATOR, 0, nullptr);
	::InsertMenu(_hGlobalMenu, LVGROUPS_ID, MF_BYCOMMAND | MF_STRING, LVGROUPS_ID, groupStr.c_str());

	bool isExtColumn = nppGUI._fileSwitcherWithoutExtColumn;
	::CheckMenuItem(_hGlobalMenu, CLMNEXT_ID, MF_BYCOMMAND | (isExtColumn ? MF_UNCHECKED : MF_CHECKED));
	bool isPathColumn = nppGUI._fileSwitcherWithoutPathColumn;
	::CheckMenuItem(_hGlobalMenu, CLMNPATH_ID, MF_BYCOMMAND | (isPathColumn ? MF_UNCHECKED : MF_CHECKED));
	bool isListViewGroups = nppGUI._fileSwitcherDisableListViewGroups;
	::CheckMenuItem(_hGlobalMenu, LVGROUPS_ID, MF_BYCOMMAND | (isListViewGroups ? MF_UNCHECKED : MF_CHECKED));
}

void VerticalFileSwitcher::popupMenuCmd(int cmdID)
{
	switch (cmdID)
	{
		case CLMNEXT_ID:
		{
			bool& isExtColumn = NppParameters::getInstance().getNppGUI()._fileSwitcherWithoutExtColumn;
			isExtColumn = !isExtColumn;
			::CheckMenuItem(_hGlobalMenu, CLMNEXT_ID, MF_BYCOMMAND | (isExtColumn ? MF_UNCHECKED : MF_CHECKED));
			reload();
		}
		break;
		case CLMNPATH_ID:
		{
			bool& isPathColumn = NppParameters::getInstance().getNppGUI()._fileSwitcherWithoutPathColumn;
			isPathColumn = !isPathColumn;
			::CheckMenuItem(_hGlobalMenu, CLMNPATH_ID, MF_BYCOMMAND | (isPathColumn ? MF_UNCHECKED : MF_CHECKED));
			reload();
		}
		break;
		case LVGROUPS_ID:
		{
			bool& isListViewGroups = NppParameters::getInstance().getNppGUI()._fileSwitcherDisableListViewGroups;
			isListViewGroups = !isListViewGroups;
			::CheckMenuItem(_hGlobalMenu, LVGROUPS_ID, MF_BYCOMMAND | (isListViewGroups ? MF_UNCHECKED : MF_CHECKED));
			reload();
		}
		break;
	}
}

void VerticalFileSwitcher::display(bool toShow) const
{
	DockingDlgInterface::display(toShow);
	_fileListView.ensureVisibleCurrentItem();	// without this call the current item may stay above visible area after the program startup
}

int VerticalFileSwitcher::getDropTarget(POINT listPoint)
{
	const HWND hList = _fileListView.getHSelf();

	// Items are grouped by view, so find the first and last ones by position, not by index
	int first = -1;
	int last = -1;
	LONG top = 0;
	LONG bottom = 0;
	const int nbItem = ListView_GetItemCount(hList);
	for (int i = 0; i < nbItem; ++i)
	{
		RECT rc{};
		if (!ListView_GetItemRect(hList, i, &rc, LVIR_BOUNDS))
			continue;
		if (first == -1 || rc.top < top)
		{
			first = i;
			top = rc.top;
		}
		if (last == -1 || rc.bottom > bottom)
		{
			last = i;
			bottom = rc.bottom;
		}
	}

	RECT headerRect{};
	const HWND hHeader = ListView_GetHeader(hList);
	if (hHeader && ::IsWindowVisible(hHeader))
		::GetClientRect(hHeader, &headerRect);

	if (listPoint.y < headerRect.bottom)
		return first;

	// The second group header is the boundary between the views: it's shown only if both have documents listed
	if (ListView_IsGroupViewEnabled(hList))
	{
		bool hasMain = false;
		bool hasSub = false;
		for (int i = 0; i < nbItem; ++i)
		{
			if (_fileListView.getOpenedDocInfo(static_cast<size_t>(i))->_iView == MAIN_VIEW)
				hasMain = true;
			else
				hasSub = true;
		}

		RECT groupRect{};
		if (hasMain && hasSub && ListView_GetGroupRect(hList, SUB_VIEW, LVGGR_HEADER, &groupRect)
			&& listPoint.y >= groupRect.top && listPoint.y < groupRect.bottom)
			return dropOnGroupHeader;
	}

	if (listPoint.y < top)
		return first;
	if (listPoint.y >= bottom)
		return last;

	LVHITTESTINFO hitInfo{};
	hitInfo.pt = listPoint;
	ListView_HitTest(hList, &hitInfo);
	const bool isOnItem = (hitInfo.flags & (LVHT_ONITEMLABEL | LVHT_ONITEMICON | LVHT_ONITEMSTATEICON)) != 0;
	return isOnItem ? hitInfo.iItem : -1;
}

// Scrolls the list by one row while the cursor is near its top or bottom edge
void VerticalFileSwitcher::scrollWhileDragging()
{
	const HWND hList = _fileListView.getHSelf();

	POINT cursor{};
	::GetCursorPos(&cursor);
	POINT listPoint = cursor;
	::ScreenToClient(hList, &listPoint);

	RECT listRect{};
	::GetClientRect(hList, &listRect);
	RECT itemRect{};
	if (!::PtInRect(&listRect, listPoint) || !ListView_GetItemRect(hList, 0, &itemRect, LVIR_BOUNDS))
		return;

	RECT headerRect{};
	const HWND hHeader = ListView_GetHeader(hList);
	if (hHeader && ::IsWindowVisible(hHeader))
		::GetClientRect(hHeader, &headerRect);

	const int rowHeight = itemRect.bottom - itemRect.top;
	int dy = 0;
	if (listPoint.y < headerRect.bottom + rowHeight)
		dy = -rowHeight;
	else if (listPoint.y >= listRect.bottom - rowHeight)
		dy = rowHeight;
	else
		return;

	ListView_Scroll(hList, 0, dy);

	// The list moved under the cursor: update the drop target and the cursor shape
	::ScreenToClient(_hSelf, &cursor);
	::SendMessage(_hSelf, WM_MOUSEMOVE, 0, MAKELPARAM(cursor.x, cursor.y));
}

void VerticalFileSwitcher::performDocDrop(int targetItem)
{
	// On the group header, the documents cross the boundary: to the end of main, or to the beginning of sub,
	// depending on the view of the grabbed document
	const bool isBoundaryDrop = targetItem == dropOnGroupHeader;
	int targetView = (_dragAnchorView == MAIN_VIEW) ? SUB_VIEW : MAIN_VIEW;
	BufferID targetBuffer = nullptr;
	if (!isBoundaryDrop)
	{
		const OpenedDocInfo* odi = _fileListView.getOpenedDocInfo(static_cast<size_t>(targetItem));
		targetView = odi->_iView;
		targetBuffer = static_cast<BufferID>(odi->_bufID);
	}

	std::vector<BufferViewInfo> selectedFiles;
	for (const auto& file : _fileListView.getSelectedFiles())
	{
		if (file._iView == targetView && file._bufID == targetBuffer)
			return;
		selectedFiles.push_back(file);
	}
	if (selectedFiles.empty())
		return;

	auto getDocIndex = [&](BufferID bufferID)
	{
		const auto docPosInfo = static_cast<int>(::SendMessage(_hParent, NPPM_GETPOSFROMBUFFERID, reinterpret_cast<WPARAM>(bufferID), targetView));
		if (docPosInfo == -1)
			return -1;
		return (docPosInfo << 2) >> 2;
	};

	struct DraggedDoc
	{
		BufferID _bufID;
		int _index;
	};

	const int initialTargetIndex = isBoundaryDrop ? -1 : getDocIndex(targetBuffer);
	if (!isBoundaryDrop && initialTargetIndex == -1)
		return;

	std::vector<BufferID> bufferIDs; // documents coming from the other view
	for (const auto& file : selectedFiles)
	{
		if (file._iView != targetView)
			bufferIDs.push_back(file._bufID);
	}

	// Dragging down puts the documents after the target, dragging up puts them before it.
	// The main view is listed above the sub view.
	bool isAfterTarget = targetView == SUB_VIEW;
	if (_dragAnchorView == targetView)
		isAfterTarget = getDocIndex(_dragAnchorBufID) < initialTargetIndex;

	// Remember what's active and where the drop target is drawn, before anything moves
	const auto activeBuffer = static_cast<BufferID>(reinterpret_cast<void*>(::SendMessage(_hParent, NPPM_GETCURRENTBUFFERID, 0, 0)));
	const int activeView = static_cast<int>(::SendMessage(_hParent, NPPM_GETCURRENTVIEW, 0, 0));
	const HWND hList = _fileListView.getHSelf();
	RECT targetRectBefore{};
	const bool hasTargetRect = !isBoundaryDrop && ListView_GetItemRect(hList, targetItem, &targetRectBefore, LVIR_BOUNDS) != FALSE;

	const int sourceView = (targetView == MAIN_VIEW) ? SUB_VIEW : MAIN_VIEW;
	const bool anyTransferred = !bufferIDs.empty()
		&& ::SendMessage(_hParent, NPPM_INTERNAL_DOCLIST_TRANSFERDOCS_TO_OTHER_VIEW, reinterpret_cast<WPARAM>(&bufferIDs), sourceView);

	std::vector<DraggedDoc> dragged;
	for (const auto& file : selectedFiles)
	{
		const int index = getDocIndex(file._bufID); // -1 if not in the target view
		if (index != -1)
			dragged.push_back({ file._bufID, index });
	}
	if (dragged.empty())
		return;

	auto sortByIndex = [](const DraggedDoc& lhs, const DraggedDoc& rhs)
	{
		return lhs._index < rhs._index;
	};
	std::sort(dragged.begin(), dragged.end(), sortByIndex);

	// A clone selected in both views ends up as one document: place it only once
	dragged.erase(std::unique(dragged.begin(), dragged.end(), [](const DraggedDoc& lhs, const DraggedDoc& rhs) { return lhs._bufID == rhs._bufID; }), dragged.end());

	bool anyMoved = anyTransferred;
	int nbPlaced = 0;
	for (const auto& doc : dragged)
	{
		const int from = getDocIndex(doc._bufID);
		const int targetIndex = getDocIndex(targetBuffer);
		if (from == -1 || (!isBoundaryDrop && targetIndex == -1))
			break;

		int to = 0;
		if (isBoundaryDrop)
			to = (targetView == SUB_VIEW) ? nbPlaced : static_cast<int>(::SendMessage(_hParent, NPPM_GETNBOPENFILES, 0, PRIMARY_VIEW)) - 1;
		else if (isAfterTarget)
			to = (from < targetIndex) ? targetIndex + nbPlaced : targetIndex + nbPlaced + 1;
		else
			to = (from < targetIndex) ? targetIndex - 1 : targetIndex;

		if (from != to)
		{
			if (!::SendMessage(_hParent, NPPM_INTERNAL_MOVEDOC, targetView, MAKELONG(from, to)))
				break;
			anyMoved = true;
		}
		++nbPlaced;
	}

	if (!anyMoved)
		return;

	// The active document stays active if it was part of the selection, otherwise the first selected one becomes active
	const bool isActiveSelected = std::any_of(selectedFiles.begin(), selectedFiles.end(),
		[&](const BufferViewInfo& file) { return file._bufID == activeBuffer && file._iView == activeView; });
	const BufferID bufferToActivate = isActiveSelected ? activeBuffer : selectedFiles.front()._bufID;
	const auto activePos = static_cast<int>(::SendMessage(_hParent, NPPM_GETPOSFROMBUFFERID, reinterpret_cast<WPARAM>(bufferToActivate), targetView));
	if (activePos != -1)
		::SendMessage(_hParent, NPPM_ACTIVATEDOC, (activePos >> 30) & 3, activePos & 0x3FFFFFFF);
	::SendMessage(_hParent, NPPM_INTERNAL_DOCORDERCHANGED, 0, getDocIndex(dragged.back()._bufID));

	// The reload resets the scroll position: scroll the drop target back to where it was drawn
	RECT targetRectAfter{};
	const int targetItemAfter = _fileListView.find(targetBuffer, targetView);
	if (hasTargetRect && targetItemAfter != -1 && ListView_GetItemRect(hList, targetItemAfter, &targetRectAfter, LVIR_BOUNDS))
		ListView_Scroll(hList, 0, targetRectAfter.top - targetRectBefore.top);

	// The reload only selects the active document: restore the selection
	ListView_SetItemState(hList, -1, 0, LVIS_SELECTED);
	for (const auto& file : selectedFiles)
	{
		const int index = _fileListView.find(file._bufID, targetView);
		if (index != -1)
			ListView_SetItemState(hList, index, LVIS_SELECTED, LVIS_SELECTED);
	}

	// Scrolls only if the active document is out of sight
	_fileListView.ensureVisibleCurrentItem();
}

void VerticalFileSwitcher::activateDoc(OpenedDocInfo *odi) const
{
	int view = odi->_iView;
	BufferID bufferID = static_cast<BufferID>(odi->_bufID);
	
	auto currentView = ::SendMessage(_hParent, NPPM_GETCURRENTVIEW, 0, 0);
	BufferID currentBufID = reinterpret_cast<BufferID>(::SendMessage(_hParent, NPPM_GETCURRENTBUFFERID, 0, 0));

	if (bufferID == currentBufID && view == currentView)
		return;
	
	const auto docPosInfo = static_cast<int>(::SendMessage(_hParent, NPPM_GETPOSFROMBUFFERID, reinterpret_cast<WPARAM>(bufferID), view));
	int view2set = docPosInfo >> 30;
	int index2Switch = (docPosInfo << 2) >> 2;

	::SendMessage(_hParent, NPPM_ACTIVATEDOC, view2set, index2Switch);
}

void VerticalFileSwitcher::closeDoc(OpenedDocInfo *odi) const
{
	int view = odi->_iView;
	BufferID bufferID = static_cast<BufferID>(odi->_bufID);
		
	const auto docPosInfo = static_cast<int>(::SendMessage(_hParent, NPPM_GETPOSFROMBUFFERID, reinterpret_cast<WPARAM>(bufferID), view));
	int view2set = docPosInfo >> 30;
	int index2Switch = (docPosInfo << 2) >> 2;

	::SendMessage(_hParent, NPPM_INTERNAL_CLOSEDOC, view2set, index2Switch);
}

SortDirection VerticalFileSwitcher::setHeaderOrder(int columnIndex)
{
	HWND hListView = _fileListView.getHSelf();
	LVCOLUMN lvc{};
	lvc.mask = LVCF_FMT;
	
	//strip HDF_SORTUP and HDF_SORTDOWN from old sort column
	if (_lastSortingColumn != columnIndex && _lastSortingDirection != SortDirection::NONE)
	{
		HWND colHeader = reinterpret_cast<HWND>(SendMessage(hListView, LVM_GETHEADER, 0, 0));
		const auto columnCount = static_cast<int>(::SendMessage(colHeader, HDM_GETITEMCOUNT, 0, 0));
		if (_lastSortingColumn < columnCount)
		{
			// Get current fmt
			SendMessage(hListView, LVM_GETCOLUMN, _lastSortingColumn, reinterpret_cast<LPARAM>(&lvc));
			
			// remove both sort-up and sort-down
			lvc.fmt = lvc.fmt & (~HDF_SORTUP) & (~HDF_SORTDOWN);
			SendMessage(hListView, LVM_SETCOLUMN, _lastSortingColumn, reinterpret_cast<LPARAM>(&lvc));
		}
		
		_lastSortingDirection = SortDirection::NONE;
	}
	
	if (_lastSortingDirection == SortDirection::NONE)
	{
		return SortDirection::UP;
	}
	
	if (_lastSortingDirection == SortDirection::UP)
	{
		return SortDirection::DOWN;
	}

	//if (_lastSortingDirection == SortDirection::DOWN)
	return SortDirection::NONE;
}

void VerticalFileSwitcher::updateHeaderArrow()
{
	HWND hListView = _fileListView.getHSelf();
	LVCOLUMN lvc{};
	lvc.mask = LVCF_FMT;
	
	SendMessage(hListView, LVM_GETCOLUMN, _lastSortingColumn, reinterpret_cast<LPARAM>(&lvc));
	
	if (_lastSortingDirection == SortDirection::UP)
	{
		lvc.fmt = (lvc.fmt | HDF_SORTUP) & ~HDF_SORTDOWN;
		SendMessage(hListView, LVM_SETCOLUMN, _lastSortingColumn, reinterpret_cast<LPARAM>(&lvc));
	}
	else if (_lastSortingDirection == SortDirection::DOWN)
	{
		lvc.fmt = (lvc.fmt & ~HDF_SORTUP) | HDF_SORTDOWN;
		SendMessage(hListView, LVM_SETCOLUMN, _lastSortingColumn, reinterpret_cast<LPARAM>(&lvc));
	}
	else if (_lastSortingDirection == SortDirection::NONE)
	{
		lvc.fmt = lvc.fmt & (~HDF_SORTUP) & (~HDF_SORTDOWN);
		SendMessage(hListView, LVM_SETCOLUMN, _lastSortingColumn, reinterpret_cast<LPARAM>(&lvc));
	}
}
