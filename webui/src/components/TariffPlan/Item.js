import { Component } from 'react';
import PropTypes from 'prop-types';

import styled from 'styled-components';
import oc from 'open-color';
import { media } from 'helpers/style-utils';

import EditIcon from 'react-icons/lib/md/edit';
import DeleteIcon from 'react-icons/lib/md/delete';

import { Tooltip, Spinner } from 'components';

const Sizer = styled.div`
  display: inline-block;
  width: 33.3%;
  padding: 0.5rem;

  ${p => p.disabled && 'opacity: 0.5; cursor: not-allowed;'};

  ${media.desktop`
    width: 50%;
  `}

  ${media.tablet`
    width: 100%;
  `}
`;

const Card = styled.div`
  position: relative;
  display: flex;
  flex-direction: column;

  background: white;
  box-shadow: 0 1px 3px rgba(0,0,0,0.12), 0 1px 2px rgba(0,0,0,0.24);
  border-left: 4px solid ${oc.blue[5]};

  transition: all 0.3s cubic-bezier(.25,.8,.25,1);
  cursor: pointer;

  ${p => p.disabled && 'pointer-events: none;'}

  .actions {
    position: absolute;
    top: 0;
    right: 0;
    width: 6rem;
    height: 100%;
    display: flex;
    align-items: center;
    justify-content: center;

    opacity: 0;
  }

  &:hover {
    box-shadow: 0 3px 6px rgba(0,0,0,0.16), 0 3px 6px rgba(0,0,0,0.23);

    .actions {
      ${p => p.disabled ? 'opacity: 0;' : 'opacity: 1;'};
    }
  }
`;

const CircleButton = styled.div`
  height: 2rem;
  width: 2rem;
  display: flex;
  align-items: center;
  justify-content: center;
  margin: 1px;

  background: white;
  color: ${oc.gray[6]};

  border-radius: 1rem;
  font-size: 1.5rem;

  &:hover {
    color: ${oc.indigo[6]};
  }

  &.delete {
    &:hover {
      color: ${oc.pink[6]};
    }
  }
`

const PlanId = styled.div`
  padding-left: 1rem;
  color: ${oc.gray[8]};
  font-size: 1.25rem;
  line-height : 3rem;
`;

const Info = styled.div`
  padding: 0 1rem 0.5rem 1rem;
  display: flex;
  gap: 1rem;

  .status {
    font-size: 0.75rem;
    padding: 0.15rem 0.5rem;
    border-radius: 0.25rem;
    color: white;
    background: ${p => p.status === 'active' ? oc.green[5] : oc.red[5]};
  }

  .rules-count {
    font-size: 0.75rem;
    color: ${oc.gray[5]};
    line-height: 1.5rem;
  }
`;

const SpinnerWrapper = styled.div`
  position: absolute;
  top: 0;
  right: 0;
  width: 4rem;
  height: 100%;
  display: flex;
  align-items: center;
  justify-content: center;
`

const propTypes = {
  tariffPlan: PropTypes.shape({
    plan_id: PropTypes.string,
    status: PropTypes.string,
    rules: PropTypes.array
  }),
  onView: PropTypes.func,
  onEdit: PropTypes.func,
  onDelete: PropTypes.func
}

class Item extends Component {
  static propTypes = {
    tariffPlan: PropTypes.shape({
      plan_id: PropTypes.string,
      status: PropTypes.string,
      rules: PropTypes.array
    }),
    onView: PropTypes.func,
    onEdit: PropTypes.func,
    onDelete: PropTypes.func
  }

  handleEdit = e => {
    e.stopPropagation();

    const {
      tariffPlan,
      onEdit,
    } = this.props;

    const {
      plan_id
    } = tariffPlan;

    onEdit(plan_id)
  }

  handleDelete = e => {
    e.stopPropagation();

    const {
      tariffPlan,
      onDelete
    } = this.props;

    const {
      plan_id
    } = tariffPlan;

    onDelete(plan_id)
  }

  render() {
    const {
      handleEdit,
      handleDelete
    } = this;

    const {
      disabled,
      tariffPlan,
      onView,
      onEdit,
      onDelete
    } = this.props;

    const {
      plan_id,
      status,
      rules
    } = tariffPlan;

    return (
      <Sizer disabled={disabled}>
        <Card disabled={disabled} onClick={() => onView(plan_id)}>
          <PlanId>{plan_id}</PlanId>
          <Info status={status}>
            <span className="status">{status}</span>
            <span className="rules-count">{(rules || []).length} rule(s)</span>
          </Info>
          <div className="actions">
            <Tooltip content='Edit' width="60px">
              <CircleButton onClick={handleEdit}><EditIcon/></CircleButton>
            </Tooltip>
            <Tooltip content='Delete' width="60px">
              <CircleButton className="delete" onClick={handleDelete}><DeleteIcon/></CircleButton>
            </Tooltip>
          </div>
          {disabled && <SpinnerWrapper><Spinner sm/></SpinnerWrapper>}
        </Card>
      </Sizer>
    )
  }
}

export default Item;
