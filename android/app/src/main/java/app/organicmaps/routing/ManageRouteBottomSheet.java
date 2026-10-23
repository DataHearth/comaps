package app.organicmaps.routing;

import static androidx.recyclerview.widget.ItemTouchHelper.*;

import android.app.Dialog;
import android.os.Bundle;
import android.view.KeyEvent;
import android.view.LayoutInflater;
import android.view.View;
import android.view.ViewGroup;
import android.widget.FrameLayout;
import android.widget.ImageView;
import androidx.annotation.NonNull;
import androidx.annotation.Nullable;
import androidx.recyclerview.widget.ItemTouchHelper;
import androidx.recyclerview.widget.LinearLayoutManager;
import androidx.recyclerview.widget.RecyclerView;
import app.organicmaps.MwmApplication;
import app.organicmaps.R;
import app.organicmaps.sdk.Framework;
import app.organicmaps.sdk.bookmarks.data.MapObject;
import app.organicmaps.sdk.routing.RouteMarkData;
import app.organicmaps.sdk.routing.RoutingController;
import app.organicmaps.util.UiUtils;
import app.organicmaps.util.bottomsheet.MenuBottomSheetFragment;
import app.organicmaps.util.bottomsheet.MenuBottomSheetItem;
import com.google.android.material.bottomsheet.BottomSheetBehavior;
import com.google.android.material.bottomsheet.BottomSheetDialog;
import com.google.android.material.bottomsheet.BottomSheetDialogFragment;
import com.google.android.material.button.MaterialButton;
import java.util.ArrayList;

public class ManageRouteBottomSheet extends BottomSheetDialogFragment
    implements View.OnClickListener, ManageRouteAdapter.ManageRouteListener,
               MenuBottomSheetFragment.MenuBottomSheetInterface
{
  private static final String ARG_HIGHLIGHT_LAT = "highlight_lat";
  private static final String ARG_HIGHLIGHT_LON = "highlight_lon";

  private static final String ADD_STOP_MENU_ID = "ADD_STOP_MENU_BOTTOM_SHEET";

  ManageRouteAdapter mManageRouteAdapter;
  ItemTouchHelper mTouchHelper;
  ImageView mMyLocationImageView;
  RecyclerView mManageRouteList;
  MaterialButton mAddStopButton;

  /**
   * @param highlightedPoint route point to scroll to and highlight when the sheet opens, or null.
   */
  @NonNull
  public static ManageRouteBottomSheet newInstance(@Nullable MapObject highlightedPoint)
  {
    ManageRouteBottomSheet fragment = new ManageRouteBottomSheet();
    if (highlightedPoint != null)
    {
      Bundle args = new Bundle();
      args.putDouble(ARG_HIGHLIGHT_LAT, highlightedPoint.getLat());
      args.putDouble(ARG_HIGHLIGHT_LON, highlightedPoint.getLon());
      fragment.setArguments(args);
    }
    return fragment;
  }

  @Override
  public View onCreateView(LayoutInflater inflater, @Nullable ViewGroup container, @Nullable Bundle savedInstanceState)
  {
    View v = inflater.inflate(R.layout.manage_route_bottom_sheet, container, false);

    MaterialButton doneButton = v.findViewById(R.id.btn__done);
    doneButton.setOnClickListener(this);

    mAddStopButton = v.findViewById(R.id.btn__add_stop);
    mAddStopButton.setOnClickListener(this);
    updateAddStopButton();

    mMyLocationImageView = v.findViewById(R.id.image_my_location);
    mMyLocationImageView.setOnClickListener(this);

    mManageRouteList = v.findViewById(R.id.manage_route_list);
    LinearLayoutManager layoutManager = new LinearLayoutManager(getContext());
    mManageRouteList.setLayoutManager(layoutManager);

    mManageRouteAdapter = new ManageRouteAdapter(getContext(), Framework.nativeGetRoutePoints(), this);

    mManageRouteList.setAdapter(mManageRouteAdapter);

    // Enable drag & drop in route list.
    mTouchHelper =
        new ItemTouchHelper(new ManageRouteItemTouchHelperCallback(mManageRouteAdapter, this::applyRoutePoints));
    mTouchHelper.attachToRecyclerView(mManageRouteList);

    Bundle args = getArguments();
    if (args != null && args.containsKey(ARG_HIGHLIGHT_LAT))
      highlightRoutePoint(args.getDouble(ARG_HIGHLIGHT_LAT), args.getDouble(ARG_HIGHLIGHT_LON));

    return v;
  }

  @NonNull
  @Override
  public Dialog onCreateDialog(@Nullable Bundle savedInstanceState)
  {
    Dialog dialog = super.onCreateDialog(savedInstanceState);
    dialog.setCanceledOnTouchOutside(true);

    // Expand bottom sheet dialog.
    dialog.setOnShowListener(dialogInterface -> {
      FrameLayout bottomSheet =
          ((BottomSheetDialog) dialogInterface).findViewById(com.google.android.material.R.id.design_bottom_sheet);

      if (bottomSheet != null)
        BottomSheetBehavior.from(bottomSheet).setState(BottomSheetBehavior.STATE_EXPANDED);
    });

    // Set key listener to detect back button pressed.
    dialog.setOnKeyListener((dialog1, keyCode, event) -> {
      if (keyCode == KeyEvent.KEYCODE_BACK && event.getAction() == KeyEvent.ACTION_UP)
      {
        // Dismiss the fragment
        dismiss();
        return true;
      }

      // Otherwise, do nothing else.
      return false;
    });

    return dialog;
  }

  @Override
  public void onClick(View v)
  {
    int buttonId = v.getId();

    if (buttonId == R.id.btn__done)
    {
      // Changes are applied as they are made.
      dismiss();
    }
    else if (buttonId == R.id.btn__add_stop)
    {
      MenuBottomSheetFragment.newInstance(ADD_STOP_MENU_ID, getString(R.string.placepage_add_stop))
          .show(getChildFragmentManager(), ADD_STOP_MENU_ID);
    }
    else if (buttonId == R.id.image_my_location)
    {
      // Get current location.
      MapObject myLocation = MwmApplication.from(requireContext()).getLocationHelper().getMyPosition();

      // Set 'My Location' as starting point of the route.
      if (myLocation != null)
      {
        mManageRouteAdapter.setMyLocationAsStartingPoint(myLocation);
        applyRoutePoints();
      }
    }
  }

  private void applyRoutePoints()
  {
    // Get route points from adapter.
    ArrayList<RouteMarkData> newRoutePoints = mManageRouteAdapter.getRoutePoints();

    // Make sure that the new route contains at least 2 points (start and destination).
    assert (newRoutePoints.size() >= 2);

    // Remove all existing route points.
    Framework.nativeRemoveRoutePoints();

    // First, add the destination point.
    Framework.addRoutePoint(newRoutePoints.get(newRoutePoints.size() - 1));

    // Secondly, add the starting point.
    Framework.addRoutePoint(newRoutePoints.get(0));

    // And then, add all intermediate points (with no reordering).
    for (int pos = 1; pos < newRoutePoints.size() - 1; pos++)
      Framework.addRoutePoint(newRoutePoints.get(pos), false);

    RoutingController.get().rebuildPlan();
    updateAddStopButton();
  }

  private void updateAddStopButton()
  {
    UiUtils.showIf(RoutingController.get().isStopPointAllowed(), mAddStopButton);
  }

  @Nullable
  @Override
  public ArrayList<MenuBottomSheetItem> getMenuBottomSheetItems(String id)
  {
    if (!ADD_STOP_MENU_ID.equals(id) || !(requireActivity() instanceof RoutingBottomMenuListener listener))
      return null;

    // Search and the map picker run outside this sheet, which reopens when they finish.
    final ArrayList<MenuBottomSheetItem> items = new ArrayList<>();
    items.add(new MenuBottomSheetItem(R.string.routing_add_stop_search, R.drawable.ic_search, () -> {
      dismiss();
      listener.onAddStopSearch();
    }));
    items.add(new MenuBottomSheetItem(R.string.routing_add_stop_pick_on_map, R.drawable.ic_show_on_map, () -> {
      dismiss();
      listener.onAddStopPickOnMap();
    }));

    final MapObject myLocation = MwmApplication.from(requireContext()).getLocationHelper().getMyPosition();
    if (myLocation != null)
      items.add(new MenuBottomSheetItem(app.organicmaps.sdk.R.string.core_my_position, R.drawable.ic_search_my_position,
                                        () -> addMyPositionStop(myLocation)));
    return items;
  }

  private void addMyPositionStop(@NonNull MapObject myLocation)
  {
    RoutingController.get().addStop(myLocation);

    mManageRouteAdapter.setRoutePoints(Framework.nativeGetRoutePoints());
    updateAddStopButton();
    highlightRoutePoint(myLocation.getLat(), myLocation.getLon());
  }

  private void highlightRoutePoint(double lat, double lon)
  {
    final int position = mManageRouteAdapter.findClosestRoutePoint(lat, lon);
    if (position < 0)
      return;

    mManageRouteList.scrollToPosition(position);
    mManageRouteAdapter.highlight(position);
  }

  @Override
  public void startDrag(RecyclerView.ViewHolder viewHolder)
  {
    // Start dragging.
    mTouchHelper.startDrag(viewHolder);
  }

  @Override
  public void showMyLocationIcon(boolean showMyLocationIcon)
  {
    // Get current location.
    MapObject myLocation = MwmApplication.from(requireContext()).getLocationHelper().getMyPosition();

    UiUtils.showIf(showMyLocationIcon && myLocation != null, mMyLocationImageView);
  }

  @Override
  public void onRoutePointDeleted(RecyclerView.ViewHolder viewHolder)
  {
    mManageRouteAdapter.deleteRoutePoint(viewHolder);

    applyRoutePoints();
  }

  private static class ManageRouteItemTouchHelperCallback extends ItemTouchHelper.Callback
  {
    private final ManageRouteAdapter mManageRouteAdapter;
    private final Runnable mOnRoutePointsMoved;
    private boolean mIsMoved = false;

    public ManageRouteItemTouchHelperCallback(ManageRouteAdapter adapter, Runnable onRoutePointsMoved)
    {
      mManageRouteAdapter = adapter;
      mOnRoutePointsMoved = onRoutePointsMoved;
    }

    @Override
    public int getMovementFlags(@NonNull RecyclerView recyclerView, @NonNull RecyclerView.ViewHolder viewHolder)
    {
      return makeMovementFlags(UP | DOWN, 0);
    }

    @Override
    public boolean isLongPressDragEnabled()
    {
      return false;
    }

    @Override
    public boolean isItemViewSwipeEnabled()
    {
      return false;
    }

    @Override
    public boolean onMove(@NonNull RecyclerView recyclerView, @NonNull RecyclerView.ViewHolder viewHolder,
                          @NonNull RecyclerView.ViewHolder target)
    {
      mManageRouteAdapter.moveRoutePoint(viewHolder, target);
      mIsMoved = true;
      return true;
    }

    @Override
    public void clearView(@NonNull RecyclerView recyclerView, @NonNull RecyclerView.ViewHolder viewHolder)
    {
      super.clearView(recyclerView, viewHolder);

      // Called when the dragged item is dropped.
      if (mIsMoved)
      {
        mIsMoved = false;
        mOnRoutePointsMoved.run();
      }
    }

    @Override
    public void onSwiped(@NonNull RecyclerView.ViewHolder viewHolder, int direction)
    {}
  }
}
